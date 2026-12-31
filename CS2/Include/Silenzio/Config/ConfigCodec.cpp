// Silenzio - Config/ConfigCodec.cpp : canonical serialization, migrations and
// the SLZ1 share-code format.

#include "Silenzio/Config/ConfigCodec.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "Silenzio/Gui/Gui.h"
#include "Silenzio/ESP/MaterialChams.h"
#include "Silenzio/Gui/MiscGroups.h"
#include "Silenzio/Skins/SkinCatalog.h"
#include "Silenzio/Skins/AgentCatalog.h"

namespace Silenzio {

namespace {

std::string FmtFloat(float v) {
    if (!std::isfinite(v)) v = 0.f;
    if (std::fabs(v) < 1e-9f) v = 0.f;
    char b[48];
    std::snprintf(b, sizeof(b), "%.6g", static_cast<double>(v));
    if (std::strcmp(b, "-0") == 0) std::snprintf(b, sizeof(b), "0");
    return b;
}

void AppendBool(std::string& out, const char* k, bool v) {
    out += k;
    out += v ? " 1\n" : " 0\n";
}
void AppendInt(std::string& out, const char* k, int v) {
    out += k; out += ' '; out += std::to_string(v); out += '\n';
}
void AppendFloat(std::string& out, const char* k, float v) {
    out += k; out += ' '; out += FmtFloat(v); out += '\n';
}
void AppendCol(std::string& out, const char* k, const float v[4]) {
    out += k;
    for (int i = 0; i < 4; ++i) { out += ' '; out += FmtFloat(v[i]); }
    out += '\n';
}
void AppendOff(std::string& out, const char* k, const EspElementOffset& o) {
    out += k; out += ' '; out += FmtFloat(o.nx); out += ' '; out += FmtFloat(o.ny);
    out += ' '; out += FmtFloat(o.px); out += ' '; out += FmtFloat(o.py); out += '\n';
}
void AppendBind(std::string& out, const char* k, const KeyBind& b) {
    char key[96];
    std::snprintf(key, sizeof(key), "%sVk", k);
    AppendInt(out, key, b.vk);
    std::snprintf(key, sizeof(key), "%sMode", k);
    AppendInt(out, key, static_cast<int>(b.mode));
}

void AppendOff2(std::string& out, const char* k, const HudElementPos& p) {
    out += k; out += ' '; out += FmtFloat(p.nx); out += ' '; out += FmtFloat(p.ny); out += '\n';
}

// ---- canonical text -----------------------------------------------------------------

} // namespace

static std::string SerializeConfig(const OverlayConfig& c, bool includeNavigation) {
    std::string o;
    o.reserve(8192);
    AppendInt(o, "cfgVersion", kConfigSchemaVersion);
    AppendBool(o, "trustedMode", c.trustedMode);
    AppendBool(o, "darkTheme", c.darkTheme);
    AppendBool(o, "liquidGlassMenu", c.liquidGlassMenu);
    AppendFloat(o, "guiScale", c.guiScale);
    AppendInt(o, "lang", c.lang);
    AppendInt(o, "colorPreset", c.colorPreset);
    AppendCol(o, "accentColor", c.accentColor);

    AppendBool(o, "espEnabled", c.espEnabled);
    AppendBool(o, "espOnlyVisible", c.espOnlyVisible);
    AppendBool(o, "espBox", c.espBox);
    AppendBool(o, "espSkeleton", c.espSkeleton);
    AppendBool(o, "espHead", c.espHead);
    AppendBool(o, "espHealth", c.espHealth);
    AppendBool(o, "espName", c.espName);
    AppendBool(o, "espWeapon", c.espWeapon);
    AppendBool(o, "espDistance", c.espDistance);
    AppendBool(o, "espSnapline", c.espSnapline);
    AppendBool(o, "espTracers", c.espTracers);
    AppendInt(o, "espBoxStyle", c.espBoxStyle);
    AppendInt(o, "espTracerStyle", c.espTracerStyle);
    AppendBool(o, "espTrackerDot", c.espTrackerDot);
    AppendBool(o, "espUseVisColors", c.espUseVisColors);
    AppendBool(o, "espArmor", c.espArmor);
    AppendBool(o, "espFlags", c.espFlags);
    AppendCol(o, "espBoxColor", c.espBoxColor);
    AppendCol(o, "espOccColor", c.espOccColor);
    AppendCol(o, "espSkelColor", c.espSkelColor);
    AppendCol(o, "espSkelOccColor", c.espSkelOccColor);
    AppendCol(o, "espTrackerColor", c.espTrackerColor);
    AppendCol(o, "espNameColor", c.espNameColor);
    AppendCol(o, "espWeaponColor", c.espWeaponColor);
    for (int e = 0; e < EspElemCount; ++e) {
        char k[64];
        std::snprintf(k, sizeof(k), "espLayout_%s", kEspElementNames[e]);
        AppendOff(o, k, c.espLayout[e]);
    }
    AppendOff(o, "espWeaponLayout_box", c.espWeaponLayout.box);
    AppendOff(o, "espWeaponLayout_name", c.espWeaponLayout.name);
    AppendOff(o, "espWeaponLayout_distance", c.espWeaponLayout.distance);

    AppendBool(o, "espWeaponWorld", c.espWeaponWorld);
    AppendBool(o, "espWeaponBox", c.espWeaponBox);
    AppendBool(o, "espWeaponDist", c.espWeaponDist);
    AppendBool(o, "espWeaponName", c.espWeaponName);
    AppendCol(o, "espWeaponWorldColor", c.espWeaponWorldColor);

    AppendBool(o, "matChamsEnabled", c.matChamsEnabled);
    for (int g = 0; g < 6; ++g) {
        char k[64];
        const auto& m = c.matChams[g];
        // Legacy single-style key mirrors the visible style for older builds.
        std::snprintf(k, sizeof(k), "matChams%d_material", g); AppendInt(o, k, m.visibleMaterial);
        std::snprintf(k, sizeof(k), "matChams%d_visMat", g); AppendInt(o, k, m.visibleMaterial);
        std::snprintf(k, sizeof(k), "matChams%d_hidMat", g); AppendInt(o, k, m.hiddenMaterial);
        std::snprintf(k, sizeof(k), "matChams%d_visEn", g); AppendBool(o, k, m.visibleEnabled);
        std::snprintf(k, sizeof(k), "matChams%d_visCol", g); AppendCol(o, k, m.visibleColor);
        std::snprintf(k, sizeof(k), "matChams%d_hidEn", g); AppendBool(o, k, m.hiddenEnabled);
        std::snprintf(k, sizeof(k), "matChams%d_hidCol", g); AppendCol(o, k, m.hiddenColor);
    }

    AppendBool(o, "noSmoke", c.noSmoke);
    AppendBool(o, "noScopeOverlay", c.noScopeOverlay);
    AppendBool(o, "noScopeBlur", c.noScopeBlur);
    AppendFloat(o, "flashMaxAlpha", c.flashMaxAlpha);
    AppendBool(o, "glowBomb", c.glowBomb);
    AppendBool(o, "glowItems", c.glowItems);
    AppendBool(o, "glowUtility", c.glowUtility);
    AppendBool(o, "glowDroppedBomb", c.glowDroppedBomb);
    AppendBool(o, "glowThrown", c.glowThrown);

    AppendBool(o, "viewFovEnabled", c.viewFovEnabled);
    AppendInt(o, "viewFov", c.viewFov);
    AppendBool(o, "viewThirdPerson", c.viewThirdPerson);
    AppendInt(o, "viewThirdPersonKey", c.viewThirdPersonKey);
    AppendInt(o, "viewThirdPersonMode", c.viewThirdPersonMode);
    AppendBool(o, "viewThirdPersonScopedOff", c.viewThirdPersonScopedOff);
    AppendBool(o, "viewmodelEnabled", c.viewmodelEnabled);
    AppendFloat(o, "viewmodelFov", c.viewmodelFov);
    AppendFloat(o, "viewmodelX", c.viewmodelX);
    AppendFloat(o, "viewmodelY", c.viewmodelY);
    AppendFloat(o, "viewmodelZ", c.viewmodelZ);

    AppendBool(o, "killEffects", c.killEffects);
    AppendInt(o, "killEffect", c.killEffect);
    AppendFloat(o, "killEffectGravity", c.killEffectGravity);
    AppendBool(o, "hitmarkerWorld", c.hitmarkerWorld);
    AppendBool(o, "hitmarkerDamage", c.hitmarkerDamage);
    AppendFloat(o, "hitmarkerDuration", c.hitmarkerDuration);
    AppendFloat(o, "hitmarkerSize", c.hitmarkerSize);
    AppendCol(o, "hitmarkerColor", c.hitmarkerColor);
    AppendCol(o, "hitmarkerKillColor", c.hitmarkerKillColor);
    AppendBool(o, "selfEffect", c.selfEffect);
    AppendInt(o, "selfEffectIndex", c.selfEffectIndex);

    AppendBool(o, "worldEspGrenades", c.worldEspGrenades);
    AppendBool(o, "worldEspGrenadeTrails", c.worldEspGrenadeTrails);
    AppendBool(o, "worldEspGrenadeTimers", c.worldEspGrenadeTimers);
    AppendBool(o, "worldEspGrenadeLanding", c.worldEspGrenadeLanding);
    AppendBool(o, "worldEspGrenadeSmokeArea", c.worldEspGrenadeSmokeArea);
    AppendBool(o, "worldEspGrenadeFireArea", c.worldEspGrenadeFireArea);
    AppendBool(o, "worldEspGrenadeNames", c.worldEspGrenadeNames);
    AppendBool(o, "worldEspItems", c.worldEspItems);
    AppendBool(o, "worldEspItemWeapons", c.worldEspItemWeapons);
    AppendBool(o, "worldEspItemUtility", c.worldEspItemUtility);
    AppendBool(o, "worldEspItemBomb", c.worldEspItemBomb);
    AppendBool(o, "worldEspItemKits", c.worldEspItemKits);
    AppendBool(o, "worldEspItemNames", c.worldEspItemNames);
    AppendBool(o, "worldEspItemAmmo", c.worldEspItemAmmo);
    AppendBool(o, "worldEspItemIcons", c.worldEspItemIcons);
    AppendBool(o, "worldEspItemBox", c.worldEspItemBox);
    AppendFloat(o, "worldEspItemIconSize", c.worldEspItemIconSize);
    AppendFloat(o, "worldEspItemTextSize", c.worldEspItemTextSize);
    for (int i = 0; i < 5; ++i) {
        char k[32];
        std::snprintf(k, sizeof(k), "grenadeColor%d", i);
        AppendCol(o, k, c.grenadeColors[i]);
    }

    AppendBool(o, "aimbotEnabled", c.aimbotEnabled);
    AppendInt(o, "aimVariant", c.aimVariant);
    AppendInt(o, "aimActivation", static_cast<int>(c.aimActivation));
    AppendBind(o, "aimBind", c.aimBind);
    AppendBind(o, "triggerBind", c.triggerBind);
    AppendBool(o, "aimbotDrawFov", c.aimbotDrawFov);
    AppendBool(o, "aimbotDrawTarget", c.aimbotDrawTarget);
    AppendBool(o, "aimbotFlashCheck", c.aimbotFlashCheck);
    AppendFloat(o, "aimbotFov", c.aimbotFov);
    AppendFloat(o, "aimbotSmooth", c.aimbotSmooth);
    AppendInt(o, "aimbotBone", c.aimbotBone);
    AppendInt(o, "aimbotHitboxMask", c.aimbotHitboxMask);
    AppendFloat(o, "aimbotTargetSwitchDelay", c.aimbotTargetSwitchDelay);
    AppendFloat(o, "hitHeadRadius", c.hitHeadRadius);
    AppendFloat(o, "hitBodyRadius", c.hitBodyRadius);
    AppendFloat(o, "hitLegsRadius", c.hitLegsRadius);
    AppendFloat(o, "hitArmsRadius", c.hitArmsRadius);

    AppendBool(o, "gateVisibility", c.gateVisibility);
    AppendInt(o, "gateMemoryMs", c.gateMemoryMs);
    AppendBool(o, "gateSmoke", c.gateSmoke);
    AppendFloat(o, "smokeRadius", c.smokeRadius);
    AppendBool(o, "gateFailOpen", c.gateFailOpen);
    AppendBool(o, "nnRecoil", c.nnRecoil);
    AppendFloat(o, "nnRecoilStrength", c.nnRecoilStrength);
    AppendBool(o, "nnRecord", c.nnRecord);
    AppendBool(o, "nnRanker", c.nnRanker);
    AppendFloat(o, "nnRankerThreshold", c.nnRankerThreshold);

    if (includeNavigation) AppendInt(o, "weaponSelected", c.weaponSelected);
    AppendBool(o, "triggerMaster", c.triggerMaster);
    AppendInt(o, "triggerFireMode", c.triggerFireMode);
    AppendBool(o, "rcsMaster", c.rcsMaster);
    AppendInt(o, "triggerHitboxMask", c.triggerHitboxMask);
    for (int p = 0; p < WeaponProfiles::kProfileCount; ++p) {
        const char* pk = WeaponProfiles::kProfiles[p].key;
        char k[96];
        const auto& a = c.aimWeapons[p];
        std::snprintf(k, sizeof(k), "aim_%s_enabled", pk); AppendBool(o, k, a.enabled);
        std::snprintf(k, sizeof(k), "aim_%s_smooth", pk); AppendFloat(o, k, a.smooth);
        std::snprintf(k, sizeof(k), "aim_%s_fov", pk); AppendFloat(o, k, a.fov);
        std::snprintf(k, sizeof(k), "aim_%s_switch", pk); AppendFloat(o, k, a.targetSwitchDelay);
        std::snprintf(k, sizeof(k), "aim_%s_hitbox", pk); AppendInt(o, k, a.hitboxMask);
        const auto& t = c.triggerWeapons[p];
        std::snprintf(k, sizeof(k), "trig_%s_enabled", pk); AppendBool(o, k, t.enabled);
        std::snprintf(k, sizeof(k), "trig_%s_useAim", pk); AppendBool(o, k, t.useAim);
        std::snprintf(k, sizeof(k), "trig_%s_sticky", pk); AppendBool(o, k, t.sticky);
        std::snprintf(k, sizeof(k), "trig_%s_delayBefore", pk); AppendFloat(o, k, t.delayBeforeMs);
        std::snprintf(k, sizeof(k), "trig_%s_delayAfter", pk); AppendFloat(o, k, t.delayAfterMs);
        std::snprintf(k, sizeof(k), "trig_%s_sprayHold", pk); AppendFloat(o, k, t.sprayHoldMs);
        const auto& r = c.rcsWeapons[p];
        std::snprintf(k, sizeof(k), "rcs_%s_enabled", pk); AppendBool(o, k, r.enabled);
        std::snprintf(k, sizeof(k), "rcs_%s_strengthX", pk); AppendFloat(o, k, r.strengthX);
        std::snprintf(k, sizeof(k), "rcs_%s_strengthY", pk); AppendFloat(o, k, r.strengthY);
        std::snprintf(k, sizeof(k), "rcs_%s_startBullet", pk); AppendInt(o, k, r.startBullet);
        std::snprintf(k, sizeof(k), "rcs_%s_errorDeg", pk); AppendFloat(o, k, r.errorDeg);
        std::snprintf(k, sizeof(k), "rcs_%s_errorHz", pk); AppendFloat(o, k, r.errorHz);
        std::snprintf(k, sizeof(k), "rcs_%s_errorJitter", pk); AppendFloat(o, k, r.errorJitter);
    }

    AppendBool(o, "bhop", c.bhop);
    AppendBool(o, "autoStrafe", c.autoStrafe);
    AppendBool(o, "autoStop", c.autoStop);
    AppendBool(o, "nullBinds", c.nullBinds);
    AppendBool(o, "jumpBug", c.jumpBug);
    AppendBool(o, "radarHack", c.radarHack);
    AppendBool(o, "noFlash", c.noFlash);
    AppendBool(o, "obsBypass", c.obsBypass);
    AppendBool(o, "knifeBot", c.knifeBot);
    AppendBool(o, "zeusBot", c.zeusBot);
    AppendBool(o, "autoAcceptMatch", c.autoAcceptMatch);
    AppendBool(o, "cancelMatchButton", c.cancelMatchButton);

    AppendBind(o, "bindMenu", c.bindMenu);
    AppendBind(o, "bindEsp", c.bindEsp);
    AppendBind(o, "bindEspOnlyVisible", c.bindEspOnlyVisible);
    AppendBind(o, "bindChams", c.bindChams);
    AppendBind(o, "bindBhop", c.bindBhop);
    AppendBind(o, "bindRadar", c.bindRadar);
    AppendBind(o, "bindNoFlash", c.bindNoFlash);
    AppendBind(o, "bindGrenadeTraj", c.bindGrenadeTraj);
    AppendBind(o, "bindSoundEsp", c.bindSoundEsp);
    for (int f = 0; f < static_cast<int>(FeatBind::Count); ++f) {
        char k[48];
        std::snprintf(k, sizeof(k), "bindFeat_%d", f);
        AppendBind(o, k, c.featBinds[f]);
    }

    AppendBool(o, "fxRain", c.fxRain);
    AppendBool(o, "fxSnow", c.fxSnow);
    AppendBool(o, "fxSparks", c.fxSparks);
    AppendFloat(o, "fxIntensity", c.fxIntensity);
    AppendCol(o, "fxRainColor", c.fxRainColor);
    AppendCol(o, "fxSnowColor", c.fxSnowColor);
    AppendCol(o, "fxSparksColor", c.fxSparksColor);

    AppendBool(o, "soundEsp", c.soundEsp);
    AppendBool(o, "soundEspChamsBurst", c.soundEspChamsBurst);
    AppendCol(o, "soundEspColor", c.soundEspColor);
    AppendFloat(o, "soundEspMaxDist", c.soundEspMaxDist);
    AppendFloat(o, "soundEspMinSpeed", c.soundEspMinSpeed);
    AppendFloat(o, "soundEspRadius", c.soundEspRadius);
    AppendFloat(o, "soundEspDuration", c.soundEspDuration);
    AppendFloat(o, "soundEspThickness", c.soundEspThickness);
    AppendInt(o, "soundEspRingCount", c.soundEspRingCount);
    AppendBool(o, "soundEspFill", c.soundEspFill);
    AppendInt(o, "soundEspStyle", c.soundEspStyle);
    AppendFloat(o, "soundEspFadeIn", c.soundEspFadeIn);
    AppendFloat(o, "soundEspStartScale", c.soundEspStartScale);
    AppendFloat(o, "soundEspEndScale", c.soundEspEndScale);
    AppendFloat(o, "soundEspStagger", c.soundEspStagger);
    AppendInt(o, "espHealthPlacement", c.espHealthPlacement);
    AppendInt(o, "espHealthStyle", c.espHealthStyle);

    AppendBool(o, "hitmarker", c.hitmarker);
    AppendBool(o, "crosshairCustom", c.crosshairCustom);
    AppendCol(o, "crosshairColor", c.crosshairColor);
    AppendFloat(o, "crosshairSize", c.crosshairSize);
    AppendFloat(o, "crosshairGap", c.crosshairGap);
    AppendFloat(o, "crosshairThick", c.crosshairThick);
    AppendBool(o, "crosshairSniper", c.crosshairSniper);
    AppendBool(o, "aimHumanize", c.aimHumanize);
    AppendFloat(o, "aimReactionMs", c.aimReactionMs);
    AppendFloat(o, "aimJitterDeg", c.aimJitterDeg);
    AppendFloat(o, "aimReacquireMs", c.aimReacquireMs);
    AppendBool(o, "spectatorList", c.spectatorList);
    AppendBool(o, "grenadeTrajectory", c.grenadeTrajectory);

    AppendBool(o, "showWatermark", c.showWatermark);
    o += "watermarkNick ";
    o += c.watermarkNick;
    o += '\n';
    AppendBool(o, "showBindsHud", c.showBindsHud);
    AppendBool(o, "showBombTimer", c.showBombTimer);
    AppendBool(o, "velocityGraph", c.velocityGraph);
    AppendInt(o, "velocitySampleRate", c.velocitySampleRate);
    AppendFloat(o, "velocitySampleLength", c.velocitySampleLength);
    AppendFloat(o, "velocityPosX", c.velocityPosX);
    AppendFloat(o, "velocityPosY", c.velocityPosY);
    AppendBool(o, "radarOverlay", c.radarOverlay);
    AppendBool(o, "radarOverlayNoRotate", c.radarOverlayNoRotate);
    AppendBool(o, "radarOverlayTeam", c.radarOverlayTeam);
    AppendFloat(o, "radarOverlayRange", c.radarOverlayRange);
    AppendFloat(o, "radarPosX", c.radarPosX);
    AppendFloat(o, "radarPosY", c.radarPosY);
    AppendBool(o, "hudLiquidGlass", c.hudLiquidGlass);
    for (int e = 0; e < HudElemCount; ++e) {
        char k[64];
        std::snprintf(k, sizeof(k), "hudLayout_%s", kHudElementNames[e]);
        AppendOff2(o, k, c.hudLayout[e]);
    }

    AppendBool(o, "skinsEnabled", c.skinsEnabled);
    if (includeNavigation) AppendInt(o, "skinPreviewTeam", c.skinPreviewTeam);
    AppendInt(o, "skinAgentCT", c.skinAgentCT);
    AppendInt(o, "skinAgentT", c.skinAgentT);
    AppendInt(o, "skinKnifeType", c.skinKnifeType);
    AppendInt(o, "skinKnifeTypeT", c.skinKnifeTypeT);
    AppendInt(o, "skinKnifePaintT", c.skinKnifePaintT);
    AppendFloat(o, "skinKnifeWearT", c.skinKnifeWearT);
    AppendInt(o, "skinKnifeSeedT", c.skinKnifeSeedT);
    AppendInt(o, "skinGloveType", c.skinGloveType);
    for (int w = 0; w < Skins::kWeaponCount; ++w) {
        char k[32];
        std::snprintf(k, sizeof(k), "skin_%d", w);
        AppendInt(o, k, c.skinSelections[w]);
        std::snprintf(k, sizeof(k), "skinWear_%d", w);
        AppendFloat(o, k, c.skinWear[w]);
        std::snprintf(k, sizeof(k), "skinSeed_%d", w);
        AppendInt(o, k, c.skinSeed[w]);
    }

    // ---- AI policy runtime (section 10) ----
    // Only model ids/hashes/styles are shared; weights and video links are never
    // serialized into the config or the share code.
    AppendBool(o, "aiAimEnabled", c.aiAimEnabled);
    AppendBool(o, "aiRecoilEnabled", c.aiRecoilEnabled);
    AppendBool(o, "aiTriggerEnabled", c.aiTriggerEnabled);
    AppendInt(o, "aiAimMode", c.aiAimMode);
    AppendInt(o, "aiRecoilMode", c.aiRecoilMode);
    AppendInt(o, "aiTriggerMode", c.aiTriggerMode);
    AppendFloat(o, "aiAimBlend", c.aiAimBlend);
    AppendFloat(o, "aiRecoilBlend", c.aiRecoilBlend);
    AppendFloat(o, "aiTriggerThreshold", c.aiTriggerThreshold);
    o += "aiAimModelId "; o += c.aiAimModelId; o += '\n';
    o += "aiRecoilModelId "; o += c.aiRecoilModelId; o += '\n';
    o += "aiTriggerModelId "; o += c.aiTriggerModelId; o += '\n';
    o += "aiAimModelHash "; o += c.aiAimModelHash; o += '\n';
    o += "aiRecoilModelHash "; o += c.aiRecoilModelHash; o += '\n';
    o += "aiTriggerModelHash "; o += c.aiTriggerModelHash; o += '\n';
    o += "aiStyleId "; o += c.aiStyleId; o += '\n';
    AppendBool(o, "aiRecordSelf", c.aiRecordSelf);
    AppendBool(o, "aiAutoTrain", c.aiAutoTrain);
    AppendBool(o, "aiAutoPromote", c.aiAutoPromote);
    AppendInt(o, "aiStreamQualityCap", c.aiStreamQualityCap);
    AppendInt(o, "aiStreamBufferMb", c.aiStreamBufferMb);
    AppendBool(o, "aiKeepFeaturesInMemory", c.aiKeepFeaturesInMemory);
    AppendBool(o, "aiShadowMode", c.aiShadowMode);
    AppendBool(o, "aiCalibrated", c.aiCalibrated);
    AppendFloat(o, "aiCalibFovDeg", c.aiCalibFovDeg);
    AppendFloat(o, "aiCalibSensitivity", c.aiCalibSensitivity);
    AppendInt(o, "aiComputeDevice", c.aiComputeDevice);
    AppendInt(o, "aiThreads", c.aiThreads);
    if (includeNavigation) AppendInt(o, "miscSubTab", SanitizeMiscSubTab(c.miscSubTab));
    AppendBool(o, "cfgAutosave", c.cfgAutosave);
    AppendBool(o, "uiToasts", c.uiToasts);
    return o;
}

std::string SerializeConfig(const OverlayConfig& cfg) {
    return SerializeConfig(cfg, true);
}

std::string SerializeConfigForComparison(const OverlayConfig& cfg) {
    return SerializeConfig(cfg, false);
}

namespace {

std::string Trim(std::string s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool ParseFloatExact(const std::string& v, float& out) {
    char* end = nullptr;
    const char* s = v.c_str();
    errno = 0;
    const float f = std::strtof(s, &end);
    if (end == s) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return false;
    if (!std::isfinite(f)) return false;
    out = f;
    return true;
}

bool ParseIntExact(const std::string& v, int& out) {
    char* end = nullptr;
    const char* s = v.c_str();
    errno = 0;
    const long n = std::strtol(s, &end, 10);
    if (end == s) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return false;
    if (n < -2147483647L || n > 2147483647L) return false;
    out = static_cast<int>(n);
    return true;
}

bool ParseColExact(const std::string& v, float out[4]) {
    char* end = nullptr;
    const char* s = v.c_str();
    float a[4]{};
    for (int i = 0; i < 4; ++i) {
        a[i] = std::strtof(s, &end);
        if (end == s || !std::isfinite(a[i])) return false;
        s = end;
    }
    while (*s == ' ' || *s == '\t') ++s;
    if (*s != '\0') return false;
    for (int i = 0; i < 4; ++i) out[i] = a[i];
    return true;
}

bool ParseOffExact(const std::string& v, EspElementOffset& o) {
    char* end = nullptr;
    const char* s = v.c_str();
    float a[4]{};
    for (int i = 0; i < 4; ++i) {
        a[i] = std::strtof(s, &end);
        if (end == s || !std::isfinite(a[i])) return false;
        s = end;
    }
    while (*s == ' ' || *s == '\t') ++s;
    if (*s != '\0') return false;
    o.nx = a[0]; o.ny = a[1]; o.px = a[2]; o.py = a[3];
    return true;
}

bool ParseOff2Exact(const std::string& v, HudElementPos& p) {
    char* end = nullptr;
    const char* s = v.c_str();
    float a[2]{};
    for (int i = 0; i < 2; ++i) {
        a[i] = std::strtof(s, &end);
        if (end == s || !std::isfinite(a[i])) return false;
        s = end;
    }
    while (*s == ' ' || *s == '\t') ++s;
    if (*s != '\0') return false;
    p.nx = a[0]; p.ny = a[1];
    return true;
}

struct Reader {
    const std::map<std::string, std::string>& m;
    std::string error{};
    bool ok = true;

    bool Fail(const std::string& msg) {
        if (ok) { ok = false; error = msg; }
        return false;
    }
    bool Bool(const char* k, bool& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        if (it->second == "1") { dst = true; return true; }
        if (it->second == "0") { dst = false; return true; }
        return Fail(std::string("invalid boolean for '") + k + "'");
    }
    bool Int(const char* k, int& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        int v = 0;
        if (!ParseIntExact(it->second, v)) return Fail(std::string("invalid integer for '") + k + "'");
        dst = v;
        return true;
    }
    bool Float(const char* k, float& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        float v = 0.f;
        if (!ParseFloatExact(it->second, v)) return Fail(std::string("invalid number for '") + k + "'");
        dst = v;
        return true;
    }
    bool Col(const char* k, float dst[4]) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        if (!ParseColExact(it->second, dst)) return Fail(std::string("invalid color for '") + k + "'");
        return true;
    }
    bool Off(const char* k, EspElementOffset& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        if (!ParseOffExact(it->second, dst)) return Fail(std::string("invalid offset for '") + k + "'");
        return true;
    }
    bool Off2(const char* k, HudElementPos& dst) {
        auto it = m.find(k);
        if (it == m.end()) return true;
        if (!ParseOff2Exact(it->second, dst)) return Fail(std::string("invalid HUD position for '") + k + "'");
        return true;
    }
    bool Bind(const char* base, KeyBind& b, bool* sawVk = nullptr) {
        char k[96];
        std::snprintf(k, sizeof(k), "%sVk", base);
        auto it = m.find(k);
        if (it != m.end()) {
            int v = 0;
            if (!ParseIntExact(it->second, v)) return Fail(std::string("invalid key code for '") + base + "'");
            b.vk = v;
            if (sawVk) *sawVk = true;
        }
        std::snprintf(k, sizeof(k), "%sMode", base);
        auto im = m.find(k);
        if (im != m.end()) {
            int v = 0;
            if (!ParseIntExact(im->second, v) || (v != 0 && v != 1))
                return Fail(std::string("invalid bind mode for '") + base + "'");
            b.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold;
        }
        return true;
    }
};

} // namespace

bool ParseConfigText(const std::string& text, OverlayConfig& out, std::string* error) {
    std::map<std::string, std::string> m;
    {
        std::istringstream ss(text);
        std::string line;
        while (std::getline(ss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const std::string t = Trim(line);
            if (t.empty() || t[0] == '#') continue;
            std::size_t sp = 0;
            while (sp < t.size() && t[sp] != ' ' && t[sp] != '\t') ++sp;
            const std::string key = t.substr(0, sp);
            const std::string val = (sp < t.size()) ? Trim(t.substr(sp)) : std::string();
            m[key] = val;
        }
    }

    // cfgVersion is mandatory: an arbitrary text must not silently import as defaults.
    auto verIt = m.find("cfgVersion");
    if (verIt == m.end()) {
        if (error) *error = "missing cfgVersion line";
        return false;
    }
    int fileVersion = 0;
    if (!ParseIntExact(verIt->second, fileVersion) || fileVersion < 1) {
        if (error) *error = "invalid cfgVersion value";
        return false;
    }
    if (fileVersion > kConfigSchemaVersion) {
        if (error) *error = "unsupported config version (newer than this build)";
        return false;
    }

    OverlayConfig nc;
    Reader r{m};

    r.Int("cfgVersion", fileVersion);
    r.Bool("trustedMode", nc.trustedMode);
    r.Bool("darkTheme", nc.darkTheme);
    r.Bool("liquidGlassMenu", nc.liquidGlassMenu);
    r.Float("guiScale", nc.guiScale);
    r.Int("lang", nc.lang);
    r.Int("colorPreset", nc.colorPreset);
    r.Col("accentColor", nc.accentColor);

    r.Bool("espEnabled", nc.espEnabled);
    r.Bool("espOnlyVisible", nc.espOnlyVisible);
    r.Bool("espBox", nc.espBox);
    r.Bool("espSkeleton", nc.espSkeleton);
    r.Bool("espHead", nc.espHead);
    r.Bool("espHealth", nc.espHealth);
    r.Bool("espName", nc.espName);
    r.Bool("espWeapon", nc.espWeapon);
    r.Bool("espDistance", nc.espDistance);
    r.Bool("espSnapline", nc.espSnapline);
    r.Bool("espTracers", nc.espTracers);
    r.Int("espBoxStyle", nc.espBoxStyle);
    r.Int("espTracerStyle", nc.espTracerStyle);
    r.Bool("espTrackerDot", nc.espTrackerDot);
    r.Bool("espUseVisColors", nc.espUseVisColors);
    r.Bool("espArmor", nc.espArmor);
    r.Bool("espFlags", nc.espFlags);
    r.Col("espBoxColor", nc.espBoxColor);
    r.Col("espOccColor", nc.espOccColor);
    r.Col("espSkelColor", nc.espSkelColor);
    r.Col("espSkelOccColor", nc.espSkelOccColor);
    r.Col("espTrackerColor", nc.espTrackerColor);
    r.Col("espNameColor", nc.espNameColor);
    r.Col("espWeaponColor", nc.espWeaponColor);
    for (int e = 0; e < EspElemCount && r.ok; ++e) {
        char k[64];
        std::snprintf(k, sizeof(k), "espLayout_%s", kEspElementNames[e]);
        r.Off(k, nc.espLayout[e]);
    }
    r.Off("espWeaponLayout_box", nc.espWeaponLayout.box);
    r.Off("espWeaponLayout_name", nc.espWeaponLayout.name);
    r.Off("espWeaponLayout_distance", nc.espWeaponLayout.distance);

    r.Bool("espWeaponWorld", nc.espWeaponWorld);
    r.Bool("espWeaponBox", nc.espWeaponBox);
    r.Bool("espWeaponDist", nc.espWeaponDist);
    r.Bool("espWeaponName", nc.espWeaponName);
    r.Col("espWeaponWorldColor", nc.espWeaponWorldColor);

    r.Bool("matChamsEnabled", nc.matChamsEnabled);
    for (int g = 0; g < 6 && r.ok; ++g) {
        char k[64];
        auto& m = nc.matChams[g];
        int legacyMat = 0;
        std::snprintf(k, sizeof(k), "matChams%d_material", g); r.Int(k, legacyMat);
        m.visibleMaterial = legacyMat;
        m.hiddenMaterial = legacyMat;
        std::snprintf(k, sizeof(k), "matChams%d_visMat", g); r.Int(k, m.visibleMaterial);
        std::snprintf(k, sizeof(k), "matChams%d_hidMat", g); r.Int(k, m.hiddenMaterial);
        std::snprintf(k, sizeof(k), "matChams%d_visEn", g); r.Bool(k, m.visibleEnabled);
        std::snprintf(k, sizeof(k), "matChams%d_visCol", g); r.Col(k, m.visibleColor);
        std::snprintf(k, sizeof(k), "matChams%d_hidEn", g); r.Bool(k, m.hiddenEnabled);
        std::snprintf(k, sizeof(k), "matChams%d_hidCol", g); r.Col(k, m.hiddenColor);
    }

    r.Bool("noSmoke", nc.noSmoke);
    r.Bool("noScopeOverlay", nc.noScopeOverlay);
    r.Bool("noScopeBlur", nc.noScopeBlur);
    r.Float("flashMaxAlpha", nc.flashMaxAlpha);
    r.Bool("glowBomb", nc.glowBomb);
    r.Bool("glowItems", nc.glowItems);
    r.Bool("glowUtility", nc.glowUtility);
    r.Bool("glowDroppedBomb", nc.glowDroppedBomb);
    r.Bool("glowThrown", nc.glowThrown);

    r.Bool("viewFovEnabled", nc.viewFovEnabled);
    r.Int("viewFov", nc.viewFov);
    r.Bool("viewThirdPerson", nc.viewThirdPerson);
    r.Int("viewThirdPersonKey", nc.viewThirdPersonKey);
    r.Int("viewThirdPersonMode", nc.viewThirdPersonMode);
    r.Bool("viewThirdPersonScopedOff", nc.viewThirdPersonScopedOff);
    r.Bool("viewmodelEnabled", nc.viewmodelEnabled);
    r.Float("viewmodelFov", nc.viewmodelFov);
    r.Float("viewmodelX", nc.viewmodelX);
    r.Float("viewmodelY", nc.viewmodelY);
    r.Float("viewmodelZ", nc.viewmodelZ);

    r.Bool("killEffects", nc.killEffects);
    r.Int("killEffect", nc.killEffect);
    r.Float("killEffectGravity", nc.killEffectGravity);
    r.Bool("hitmarkerWorld", nc.hitmarkerWorld);
    r.Bool("hitmarkerDamage", nc.hitmarkerDamage);
    r.Float("hitmarkerDuration", nc.hitmarkerDuration);
    r.Float("hitmarkerSize", nc.hitmarkerSize);
    r.Col("hitmarkerColor", nc.hitmarkerColor);
    r.Col("hitmarkerKillColor", nc.hitmarkerKillColor);
    r.Bool("selfEffect", nc.selfEffect);
    r.Int("selfEffectIndex", nc.selfEffectIndex);

    r.Bool("worldEspGrenades", nc.worldEspGrenades);
    r.Bool("worldEspGrenadeTrails", nc.worldEspGrenadeTrails);
    r.Bool("worldEspGrenadeTimers", nc.worldEspGrenadeTimers);
    r.Bool("worldEspGrenadeLanding", nc.worldEspGrenadeLanding);
    r.Bool("worldEspGrenadeSmokeArea", nc.worldEspGrenadeSmokeArea);
    r.Bool("worldEspGrenadeFireArea", nc.worldEspGrenadeFireArea);
    r.Bool("worldEspGrenadeNames", nc.worldEspGrenadeNames);
    r.Bool("worldEspItems", nc.worldEspItems);
    r.Bool("worldEspItemWeapons", nc.worldEspItemWeapons);
    r.Bool("worldEspItemUtility", nc.worldEspItemUtility);
    r.Bool("worldEspItemBomb", nc.worldEspItemBomb);
    r.Bool("worldEspItemKits", nc.worldEspItemKits);
    r.Bool("worldEspItemNames", nc.worldEspItemNames);
    r.Bool("worldEspItemAmmo", nc.worldEspItemAmmo);
    r.Bool("worldEspItemIcons", nc.worldEspItemIcons);
    r.Bool("worldEspItemBox", nc.worldEspItemBox);
    r.Float("worldEspItemIconSize", nc.worldEspItemIconSize);
    r.Float("worldEspItemTextSize", nc.worldEspItemTextSize);
    for (int i = 0; i < 5 && r.ok; ++i) {
        char k[32];
        std::snprintf(k, sizeof(k), "grenadeColor%d", i);
        r.Col(k, nc.grenadeColors[i]);
    }

    r.Bool("aimbotEnabled", nc.aimbotEnabled);
    r.Int("aimVariant", nc.aimVariant);
    {
        auto it = m.find("aimActivation");
        if (it != m.end()) {
            int v = 0;
            if (!ParseIntExact(it->second, v)) r.Fail("invalid integer for 'aimActivation'");
            else nc.aimActivation = static_cast<AimActivation>(v);
        }
    }
    r.Bind("aimBind", nc.aimBind);
    r.Bind("triggerBind", nc.triggerBind);
    r.Bool("aimbotDrawFov", nc.aimbotDrawFov);
    r.Bool("aimbotDrawTarget", nc.aimbotDrawTarget);
    r.Bool("aimbotFlashCheck", nc.aimbotFlashCheck);
    r.Float("aimbotFov", nc.aimbotFov);
    r.Float("aimbotSmooth", nc.aimbotSmooth);
    r.Int("aimbotBone", nc.aimbotBone);
    r.Int("aimbotHitboxMask", nc.aimbotHitboxMask);
    r.Float("aimbotTargetSwitchDelay", nc.aimbotTargetSwitchDelay);
    r.Float("hitHeadRadius", nc.hitHeadRadius);
    r.Float("hitBodyRadius", nc.hitBodyRadius);
    r.Float("hitLegsRadius", nc.hitLegsRadius);
    r.Float("hitArmsRadius", nc.hitArmsRadius);

    r.Bool("gateVisibility", nc.gateVisibility);
    r.Int("gateMemoryMs", nc.gateMemoryMs);
    r.Bool("gateSmoke", nc.gateSmoke);
    r.Float("smokeRadius", nc.smokeRadius);
    r.Bool("gateFailOpen", nc.gateFailOpen);
    r.Bool("nnRecoil", nc.nnRecoil);
    r.Float("nnRecoilStrength", nc.nnRecoilStrength);
    r.Bool("nnRecord", nc.nnRecord);
    r.Bool("nnRanker", nc.nnRanker);
    r.Float("nnRankerThreshold", nc.nnRankerThreshold);

    int legacyWeaponSelected = 0;
    bool sawWeaponSelected = false;
    {
        auto it = m.find("weaponSelected");
        if (it != m.end()) {
            if (!ParseIntExact(it->second, legacyWeaponSelected))
                r.Fail("invalid integer for 'weaponSelected'");
            else sawWeaponSelected = true;
        }
    }
    r.Bool("triggerMaster", nc.triggerMaster);
    r.Int("triggerFireMode", nc.triggerFireMode);
    r.Bool("rcsMaster", nc.rcsMaster);
    r.Int("triggerHitboxMask", nc.triggerHitboxMask);

    // Stable profile keys (schema v4+).
    struct ProfileKey { int id; const char* key; };
    std::vector<ProfileKey> pkeys;
    for (int p = 0; p < WeaponProfiles::kProfileCount; ++p)
        pkeys.push_back({ p, WeaponProfiles::kProfiles[p].key });

    for (const auto& pk : pkeys) {
        char k[96];
        std::snprintf(k, sizeof(k), "aim_%s_enabled", pk.key);      r.Bool(k, nc.aimWeapons[pk.id].enabled);
        std::snprintf(k, sizeof(k), "aim_%s_smooth", pk.key);       r.Float(k, nc.aimWeapons[pk.id].smooth);
        std::snprintf(k, sizeof(k), "aim_%s_fov", pk.key);          r.Float(k, nc.aimWeapons[pk.id].fov);
        std::snprintf(k, sizeof(k), "aim_%s_switch", pk.key);       r.Float(k, nc.aimWeapons[pk.id].targetSwitchDelay);
        std::snprintf(k, sizeof(k), "aim_%s_hitbox", pk.key);       r.Int(k, nc.aimWeapons[pk.id].hitboxMask);
        std::snprintf(k, sizeof(k), "trig_%s_enabled", pk.key);     r.Bool(k, nc.triggerWeapons[pk.id].enabled);
        std::snprintf(k, sizeof(k), "trig_%s_useAim", pk.key);      r.Bool(k, nc.triggerWeapons[pk.id].useAim);
        std::snprintf(k, sizeof(k), "trig_%s_sticky", pk.key);      r.Bool(k, nc.triggerWeapons[pk.id].sticky);
        std::snprintf(k, sizeof(k), "trig_%s_delayBefore", pk.key); r.Float(k, nc.triggerWeapons[pk.id].delayBeforeMs);
        std::snprintf(k, sizeof(k), "trig_%s_delayAfter", pk.key);  r.Float(k, nc.triggerWeapons[pk.id].delayAfterMs);
        std::snprintf(k, sizeof(k), "trig_%s_sprayHold", pk.key);   r.Float(k, nc.triggerWeapons[pk.id].sprayHoldMs);
        std::snprintf(k, sizeof(k), "rcs_%s_enabled", pk.key);      r.Bool(k, nc.rcsWeapons[pk.id].enabled);
        std::snprintf(k, sizeof(k), "rcs_%s_strengthX", pk.key);    r.Float(k, nc.rcsWeapons[pk.id].strengthX);
        std::snprintf(k, sizeof(k), "rcs_%s_strengthY", pk.key);    r.Float(k, nc.rcsWeapons[pk.id].strengthY);
        std::snprintf(k, sizeof(k), "rcs_%s_startBullet", pk.key);  r.Int(k, nc.rcsWeapons[pk.id].startBullet);
        std::snprintf(k, sizeof(k), "rcs_%s_errorDeg", pk.key);     r.Float(k, nc.rcsWeapons[pk.id].errorDeg);
        std::snprintf(k, sizeof(k), "rcs_%s_errorHz", pk.key);      r.Float(k, nc.rcsWeapons[pk.id].errorHz);
        std::snprintf(k, sizeof(k), "rcs_%s_errorJitter", pk.key);  r.Float(k, nc.rcsWeapons[pk.id].errorJitter);
    }

    r.Bool("bhop", nc.bhop);
    r.Bool("autoStrafe", nc.autoStrafe);
    r.Bool("autoStop", nc.autoStop);
    r.Bool("nullBinds", nc.nullBinds);
    r.Bool("jumpBug", nc.jumpBug);
    r.Bool("radarHack", nc.radarHack);
    r.Bool("noFlash", nc.noFlash);
    r.Bool("obsBypass", nc.obsBypass);
    r.Bool("knifeBot", nc.knifeBot);
    r.Bool("zeusBot", nc.zeusBot);
    r.Bool("autoAcceptMatch", nc.autoAcceptMatch);
    r.Bool("cancelMatchButton", nc.cancelMatchButton);

    r.Bind("bindMenu", nc.bindMenu);
    r.Bind("bindEsp", nc.bindEsp);
    r.Bind("bindEspOnlyVisible", nc.bindEspOnlyVisible);
    r.Bind("bindChams", nc.bindChams);
    r.Bind("bindBhop", nc.bindBhop);
    r.Bind("bindRadar", nc.bindRadar);
    r.Bind("bindNoFlash", nc.bindNoFlash);
    r.Bind("bindGrenadeTraj", nc.bindGrenadeTraj);
    r.Bind("bindSoundEsp", nc.bindSoundEsp);
    for (int f = 0; f < static_cast<int>(FeatBind::Count) && r.ok; ++f) {
        char k[48];
        std::snprintf(k, sizeof(k), "bindFeat_%d", f);
        r.Bind(k, nc.featBinds[f]);
    }

    r.Bool("fxRain", nc.fxRain);
    r.Bool("fxSnow", nc.fxSnow);
    r.Bool("fxSparks", nc.fxSparks);
    r.Float("fxIntensity", nc.fxIntensity);
    r.Col("fxRainColor", nc.fxRainColor);
    r.Col("fxSnowColor", nc.fxSnowColor);
    r.Col("fxSparksColor", nc.fxSparksColor);

    r.Bool("soundEsp", nc.soundEsp);
    r.Bool("soundEspChamsBurst", nc.soundEspChamsBurst);
    r.Col("soundEspColor", nc.soundEspColor);
    r.Float("soundEspMaxDist", nc.soundEspMaxDist);
    r.Float("soundEspMinSpeed", nc.soundEspMinSpeed);
    r.Float("soundEspRadius", nc.soundEspRadius);
    r.Float("soundEspDuration", nc.soundEspDuration);
    r.Float("soundEspThickness", nc.soundEspThickness);
    r.Int("soundEspRingCount", nc.soundEspRingCount);
    r.Bool("soundEspFill", nc.soundEspFill);
    r.Int("soundEspStyle", nc.soundEspStyle);
    r.Float("soundEspFadeIn", nc.soundEspFadeIn);
    r.Float("soundEspStartScale", nc.soundEspStartScale);
    r.Float("soundEspEndScale", nc.soundEspEndScale);
    r.Float("soundEspStagger", nc.soundEspStagger);
    r.Int("espHealthPlacement", nc.espHealthPlacement);
    r.Int("espHealthStyle", nc.espHealthStyle);

    r.Bool("hitmarker", nc.hitmarker);
    r.Bool("crosshairCustom", nc.crosshairCustom);
    r.Col("crosshairColor", nc.crosshairColor);
    r.Float("crosshairSize", nc.crosshairSize);
    r.Float("crosshairGap", nc.crosshairGap);
    r.Float("crosshairThick", nc.crosshairThick);
    r.Bool("crosshairSniper", nc.crosshairSniper);
    r.Bool("aimHumanize", nc.aimHumanize);
    r.Float("aimReactionMs", nc.aimReactionMs);
    r.Float("aimJitterDeg", nc.aimJitterDeg);
    r.Float("aimReacquireMs", nc.aimReacquireMs);
    r.Bool("spectatorList", nc.spectatorList);
    r.Bool("grenadeTrajectory", nc.grenadeTrajectory);

    r.Bool("showWatermark", nc.showWatermark);
    {
        auto it = m.find("watermarkNick");
        if (it != m.end()) {
            std::snprintf(nc.watermarkNick, sizeof(nc.watermarkNick), "%s", it->second.c_str());
        }
    }
    r.Bool("showBindsHud", nc.showBindsHud);
    r.Bool("showBombTimer", nc.showBombTimer);
    r.Bool("velocityGraph", nc.velocityGraph);
    r.Int("velocitySampleRate", nc.velocitySampleRate);
    r.Float("velocitySampleLength", nc.velocitySampleLength);
    r.Float("velocityPosX", nc.velocityPosX);
    r.Float("velocityPosY", nc.velocityPosY);
    r.Bool("radarOverlay", nc.radarOverlay);
    r.Bool("radarOverlayNoRotate", nc.radarOverlayNoRotate);
    r.Bool("radarOverlayTeam", nc.radarOverlayTeam);
    r.Float("radarOverlayRange", nc.radarOverlayRange);
    r.Float("radarPosX", nc.radarPosX);
    r.Float("radarPosY", nc.radarPosY);
    r.Bool("hudLiquidGlass", nc.hudLiquidGlass);
    for (int e = 0; e < HudElemCount && r.ok; ++e) {
        char k[64];
        std::snprintf(k, sizeof(k), "hudLayout_%s", kHudElementNames[e]);
        r.Off2(k, nc.hudLayout[e]);
    }

    r.Bool("skinsEnabled", nc.skinsEnabled);
    r.Int("skinPreviewTeam", nc.skinPreviewTeam);
    r.Int("skinAgentCT", nc.skinAgentCT);
    r.Int("skinAgentT", nc.skinAgentT);
    r.Int("skinKnifeType", nc.skinKnifeType);
    r.Int("skinKnifeTypeT", nc.skinKnifeTypeT);
    r.Int("skinKnifePaintT", nc.skinKnifePaintT);
    r.Float("skinKnifeWearT", nc.skinKnifeWearT);
    r.Int("skinKnifeSeedT", nc.skinKnifeSeedT);
    r.Int("skinGloveType", nc.skinGloveType);
    for (int w = 0; w < Skins::kWeaponCount && r.ok; ++w) {
        char k[32];
        std::snprintf(k, sizeof(k), "skin_%d", w);
        r.Int(k, nc.skinSelections[w]);
        std::snprintf(k, sizeof(k), "skinWear_%d", w);
        r.Float(k, nc.skinWear[w]);
        std::snprintf(k, sizeof(k), "skinSeed_%d", w);
        r.Int(k, nc.skinSeed[w]);
    }

    // ---- AI policy runtime (section 10) ----
    r.Bool("aiAimEnabled", nc.aiAimEnabled);
    r.Bool("aiRecoilEnabled", nc.aiRecoilEnabled);
    r.Bool("aiTriggerEnabled", nc.aiTriggerEnabled);
    r.Int("aiAimMode", nc.aiAimMode);
    r.Int("aiRecoilMode", nc.aiRecoilMode);
    r.Int("aiTriggerMode", nc.aiTriggerMode);
    r.Float("aiAimBlend", nc.aiAimBlend);
    r.Float("aiRecoilBlend", nc.aiRecoilBlend);
    r.Float("aiTriggerThreshold", nc.aiTriggerThreshold);
    auto readStr = [&](const char* k, char* dst, std::size_t sz) {
        auto it = m.find(k);
        if (it == m.end()) return;
        std::snprintf(dst, sz, "%s", it->second.c_str());
    };
    readStr("aiAimModelId", nc.aiAimModelId, sizeof(nc.aiAimModelId));
    readStr("aiRecoilModelId", nc.aiRecoilModelId, sizeof(nc.aiRecoilModelId));
    readStr("aiTriggerModelId", nc.aiTriggerModelId, sizeof(nc.aiTriggerModelId));
    readStr("aiAimModelHash", nc.aiAimModelHash, sizeof(nc.aiAimModelHash));
    readStr("aiRecoilModelHash", nc.aiRecoilModelHash, sizeof(nc.aiRecoilModelHash));
    readStr("aiTriggerModelHash", nc.aiTriggerModelHash, sizeof(nc.aiTriggerModelHash));
    readStr("aiStyleId", nc.aiStyleId, sizeof(nc.aiStyleId));
    r.Bool("aiRecordSelf", nc.aiRecordSelf);
    r.Bool("aiAutoTrain", nc.aiAutoTrain);
    r.Bool("aiAutoPromote", nc.aiAutoPromote);
    r.Int("aiStreamQualityCap", nc.aiStreamQualityCap);
    r.Int("aiStreamBufferMb", nc.aiStreamBufferMb);
    r.Bool("aiKeepFeaturesInMemory", nc.aiKeepFeaturesInMemory);
    r.Bool("aiShadowMode", nc.aiShadowMode);
    r.Bool("aiCalibrated", nc.aiCalibrated);
    r.Float("aiCalibFovDeg", nc.aiCalibFovDeg);
    r.Float("aiCalibSensitivity", nc.aiCalibSensitivity);
    r.Int("aiComputeDevice", nc.aiComputeDevice);
    r.Int("aiThreads", nc.aiThreads);
    r.Int("miscSubTab", nc.miscSubTab);
    r.Bool("cfgAutosave", nc.cfgAutosave);
    r.Bool("uiToasts", nc.uiToasts);
    // Optional legacy field (activeTab is UI-only and not serialized anymore).
    // Before schema 9 the index 5 meant Settings; it must not open Skins now.
    {
        auto it = m.find("activeTab");
        if (it != m.end()) {
            int tab = 0;
            if (!ParseIntExact(it->second, tab)) r.Fail("invalid integer for 'activeTab'");
            else if (fileVersion < 9 && tab == 5) nc.activeTab = 6;
            else nc.activeTab = tab;
        }
    }

    // ---- legacy schema migrations (v1..v3) -----------------------------------------
    using TrigCfg = OverlayConfig::TriggerWeaponCfg;
    using RcsCfg  = OverlayConfig::RcsCfg;
    TrigCfg legacyTrig[14]{};
    RcsCfg  legacyRcs[14]{};
    bool legacyTrigSeen[14]{};
    bool legacyRcsSeen[14]{};

    if (fileVersion < 4) {
        for (const auto& kv : m) {
            int w = -1; char field[40]{};
            if (std::sscanf(kv.first.c_str(), "trig%d_%39s", &w, field) == 2 && w >= 0 && w < 14) {
                if (!std::strcmp(field, "enabled")) {
                    // Old per-weapon gate: ignored by design.
                } else if (!std::strcmp(field, "useAim")) {
                    int v = 0;
                    if (ParseIntExact(kv.second, v)) { legacyTrig[w].useAim = v != 0; legacyTrigSeen[w] = true; }
                } else if (!std::strcmp(field, "sticky")) {
                    int v = 0;
                    if (ParseIntExact(kv.second, v)) { legacyTrig[w].sticky = v != 0; legacyTrigSeen[w] = true; }
                } else if (!std::strcmp(field, "delayBefore")) {
                    float v = 0.f;
                    if (ParseFloatExact(kv.second, v)) { legacyTrig[w].delayBeforeMs = v; legacyTrigSeen[w] = true; }
                } else if (!std::strcmp(field, "delayAfter")) {
                    float v = 0.f;
                    if (ParseFloatExact(kv.second, v)) { legacyTrig[w].delayAfterMs = v; legacyTrigSeen[w] = true; }
                }
            } else if (std::sscanf(kv.first.c_str(), "rcs%d_%39s", &w, field) == 2 && w >= 0 && w < 14) {
                if (!std::strcmp(field, "enabled")) {
                    // Old per-weapon gate: ignored by design.
                } else {
                    auto setF = [&](float& dst) {
                        float v = 0.f;
                        if (ParseFloatExact(kv.second, v)) { dst = v; legacyRcsSeen[w] = true; }
                    };
                    auto setI = [&](int& dst) {
                        int v = 0;
                        if (ParseIntExact(kv.second, v)) { dst = v; legacyRcsSeen[w] = true; }
                    };
                    if (!std::strcmp(field, "strengthX")) setF(legacyRcs[w].strengthX);
                    else if (!std::strcmp(field, "strengthY")) setF(legacyRcs[w].strengthY);
                    else if (!std::strcmp(field, "startBullet")) setI(legacyRcs[w].startBullet);
                    else if (!std::strcmp(field, "errorDeg")) setF(legacyRcs[w].errorDeg);
                    else if (!std::strcmp(field, "errorHz")) setF(legacyRcs[w].errorHz);
                    else if (!std::strcmp(field, "errorJitter")) setF(legacyRcs[w].errorJitter);
                }
            }
        }
        for (int w = 0; w < 14; ++w) {
            const int id = WeaponProfiles::MigrateLegacySlot(w);
            if (id < 0) continue;
            if (legacyTrigSeen[w]) nc.triggerWeapons[id] = legacyTrig[w];
            if (legacyRcsSeen[w])  nc.rcsWeapons[id] = legacyRcs[w];
        }
    }

    if (fileVersion < 2) {
        // v2: RCS tracks the exact extrapolated PunchAt; reset stale saved values.
        for (int p = 0; p < OverlayConfig::kWeaponCount; ++p) nc.rcsWeapons[p] = RcsCfg{};
        nc.nnRecoil = false;
        nc.nnRecoilStrength = 0.f;
    }

    if (fileVersion < 5) {
        // v5: per-weapon Aimbot profiles inherit the old global Aimbot values, and
        // the old shared shotgun profile is copied to every individual shotgun.
        for (int p = 0; p < WeaponProfiles::kProfileCount; ++p) {
            const char* pk = WeaponProfiles::kProfiles[p].key;
            char k[96];
            std::snprintf(k, sizeof(k), "aim_%s_smooth", pk);
            if (m.find(k) == m.end()) {
                nc.aimWeapons[p].smooth = nc.aimbotSmooth;
                nc.aimWeapons[p].fov = nc.aimbotFov;
                nc.aimWeapons[p].targetSwitchDelay = nc.aimbotTargetSwitchDelay;
                nc.aimWeapons[p].hitboxMask = nc.aimbotHitboxMask;
            }
        }
        const int shotIds[] = {
            WeaponProfiles::kNova, WeaponProfiles::kXm1014,
            WeaponProfiles::kMag7, WeaponProfiles::kSawedOff
        };
        for (int id : shotIds) {
            const char* pk = WeaponProfiles::kProfiles[id].key;
            char k[96];
            std::snprintf(k, sizeof(k), "trig_%s_sticky", pk);
            if (m.find(k) == m.end()) {
                nc.triggerWeapons[id] = nc.triggerWeapons[WeaponProfiles::kShotgun];
                nc.rcsWeapons[id] = nc.rcsWeapons[WeaponProfiles::kShotgun];
            }
        }
    }

    if (sawWeaponSelected) {
        if (fileVersion < 4)
            nc.weaponSelected = WeaponProfiles::MigrateLegacySlot(legacyWeaponSelected);
        else
            nc.weaponSelected = legacyWeaponSelected;
    }

    if (!r.ok) {
        if (error) *error = r.error;
        return false;
    }

    // ---- sanitize / clamp -----------------------------------------------------------
    auto clampRadius = [](float& rad) {
        if (!std::isfinite(rad)) rad = 4.f;
        rad = std::clamp(rad, 0.5f, 40.f);
    };
    clampRadius(nc.hitHeadRadius);
    clampRadius(nc.hitBodyRadius);
    clampRadius(nc.hitLegsRadius);
    clampRadius(nc.hitArmsRadius);
    ClampEspLayout(nc.espLayout);
    LockEspEnemyBox(nc.espLayout);
    ClampWeaponEspLayout(nc.espWeaponLayout);
    if (!std::isfinite(nc.guiScale)) nc.guiScale = 1.0f;
    nc.guiScale = std::clamp(nc.guiScale, 0.75f, 1.5f);
    nc.aimVariant = (nc.aimVariant == 1) ? 1 : 0;
    {
        const int act = static_cast<int>(nc.aimActivation);
        if (act < static_cast<int>(AimActivation::Always) ||
            act > static_cast<int>(AimActivation::OnAttack))
            nc.aimActivation = AimActivation::OnKey;
    }
    if (!WeaponProfiles::IsValidProfile(nc.weaponSelected))
        nc.weaponSelected = WeaponProfiles::kAk47;
    nc.weaponSelected = WeaponProfiles::SanitizeSelectedProfile(nc.weaponSelected);
    for (int p = 0; p < OverlayConfig::kWeaponCount; ++p) {
        auto& a = nc.aimWeapons[p];
        if (!std::isfinite(a.smooth)) a.smooth = 3.f;
        if (!std::isfinite(a.fov)) a.fov = 5.f;
        if (!std::isfinite(a.targetSwitchDelay)) a.targetSwitchDelay = 0.f;
        a.smooth = std::clamp(a.smooth, 0.1f, 50.f);
        a.fov = std::clamp(a.fov, 0.1f, 85.f);
        a.targetSwitchDelay = std::clamp(a.targetSwitchDelay, 0.f, 2000.f);
        a.hitboxMask = std::clamp(a.hitboxMask, 1, 15);
    }
    auto sanitizeBind = [](KeyBind& bind, int fallbackVk) {
        if (bind.vk < 0 || bind.vk >= 256) bind.vk = fallbackVk;
        const int mode = static_cast<int>(bind.mode);
        if (mode != static_cast<int>(BindMode::Hold) &&
            mode != static_cast<int>(BindMode::Toggle))
            bind.mode = BindMode::Hold;
    };
    sanitizeBind(nc.aimBind, 0);
    sanitizeBind(nc.triggerBind, 0);
    sanitizeBind(nc.bindMenu, VK_DELETE);
    sanitizeBind(nc.bindEsp, 0);
    sanitizeBind(nc.bindEspOnlyVisible, 0);
    sanitizeBind(nc.bindChams, 0);
    sanitizeBind(nc.bindBhop, 0);
    sanitizeBind(nc.bindRadar, 0);
    sanitizeBind(nc.bindNoFlash, 0);
    sanitizeBind(nc.bindGrenadeTraj, 0);
    sanitizeBind(nc.bindSoundEsp, 0);
    for (int f = 0; f < static_cast<int>(FeatBind::Count); ++f)
        sanitizeBind(nc.featBinds[f], 0);
    if (nc.activeTab < 0 || nc.activeTab > 6) nc.activeTab = 0;
    if (nc.visualSubTab < 0 || nc.visualSubTab > 4) nc.visualSubTab = 0;
    nc.skinPreviewTeam = (nc.skinPreviewTeam == Skins::kTeamT) ? Skins::kTeamT : Skins::kTeamCT;
    {
        if (nc.skinKnifeType != 0 && !Skins::IsSupportedKnifeType(nc.skinKnifeType))
            nc.skinKnifeType = 0;
        if (nc.skinKnifeTypeT != 0 && !Skins::IsSupportedKnifeType(nc.skinKnifeTypeT))
            nc.skinKnifeTypeT = 0;
        if (!Skins::IsSupportedGloveType(nc.skinGloveType))
            nc.skinGloveType = 0;
    }
    // Removed/replaced legacy features are forced off on load.
    nc.espWeaponWorld = false;
    nc.fxKillAnim = false;
    nc.espBoxStyle = std::clamp(nc.espBoxStyle, 0, 3);
    nc.espTracerStyle = std::clamp(nc.espTracerStyle, 0, 1);
    for (int g = 0; g < 6; ++g) {
        nc.matChams[g].visibleMaterial = std::clamp(nc.matChams[g].visibleMaterial, 0, MatChams::kMaterialCount - 1);
        nc.matChams[g].hiddenMaterial = std::clamp(nc.matChams[g].hiddenMaterial, 0, MatChams::kMaterialCount - 1);
    }
    nc.flashMaxAlpha = std::clamp(nc.flashMaxAlpha, 0.f, 255.f);
    nc.killEffect = std::clamp(nc.killEffect, 0, 16);
    nc.killEffectGravity = std::clamp(nc.killEffectGravity, -1.f, 1.f);
    nc.hitmarkerDuration = std::clamp(nc.hitmarkerDuration, 0.1f, 2.f);
    nc.hitmarkerSize = std::clamp(nc.hitmarkerSize, 1.f, 80.f);
    nc.selfEffectIndex = std::clamp(nc.selfEffectIndex, 0, 12);
    nc.viewFov = std::clamp(nc.viewFov, 60, 140);
    nc.viewThirdPersonKey = std::clamp(nc.viewThirdPersonKey, 0, 255);
    nc.viewThirdPersonMode = std::clamp(nc.viewThirdPersonMode, 0, 2);
    if (!std::isfinite(nc.viewmodelFov)) nc.viewmodelFov = 68.f;
    nc.viewmodelFov = std::clamp(nc.viewmodelFov, 40.f, 120.f);
    auto clampVmOffset = [](float& v) {
        if (!std::isfinite(v)) v = 0.f;
        v = std::clamp(v, -20.f, 20.f);
    };
    clampVmOffset(nc.viewmodelX);
    clampVmOffset(nc.viewmodelY);
    clampVmOffset(nc.viewmodelZ);
    nc.velocitySampleRate = std::clamp(nc.velocitySampleRate, 5, 120);
    nc.velocitySampleLength = std::clamp(nc.velocitySampleLength, 1.f, 30.f);
    nc.velocityPosX = std::clamp(nc.velocityPosX, 0.f, 4000.f);
    nc.velocityPosY = std::clamp(nc.velocityPosY, 0.f, 4000.f);
    nc.radarOverlayRange = std::clamp(nc.radarOverlayRange, 200.f, 8000.f);
    nc.radarPosX = std::clamp(nc.radarPosX, 0.f, 4000.f);
    nc.radarPosY = std::clamp(nc.radarPosY, 0.f, 4000.f);
    {
        const int ctCount = Skins::AgentsForTeamCount(Skins::kTeamCT);
        const int tCount = Skins::AgentsForTeamCount(Skins::kTeamT);
        nc.skinAgentCT = std::clamp(nc.skinAgentCT, 0, std::max(0, ctCount - 1));
        nc.skinAgentT = std::clamp(nc.skinAgentT, 0, std::max(0, tCount - 1));
    }
    {
        const Skins::Catalog& cat = Skins::Shared();
        for (int w = 0; w < Skins::kWeaponCount; ++w) {
            nc.skinSelections[w] = cat.SanitizePaintKit(w, nc.skinSelections[w]);
            // 0 = factory default (runtime maps it to 0.0001); otherwise 0.0001..1.
            if (!std::isfinite(nc.skinWear[w]) || nc.skinWear[w] < 0.0f)
                nc.skinWear[w] = 0.0f;
            nc.skinWear[w] = std::clamp(nc.skinWear[w], 0.0f, 1.0f);
            nc.skinSeed[w] = std::clamp(nc.skinSeed[w], 0, 1000);
        }
        const Skins::WeaponInfo* kw = cat.WeaponByKey("knife");
        const int knifeWeaponId = kw ? kw->id : 34;
        nc.skinKnifePaintT = cat.SanitizePaintKit(knifeWeaponId, nc.skinKnifePaintT);
        if (!std::isfinite(nc.skinKnifeWearT) || nc.skinKnifeWearT < 0.0f)
            nc.skinKnifeWearT = 0.0f;
        nc.skinKnifeWearT = std::clamp(nc.skinKnifeWearT, 0.0f, 1.0f);
        nc.skinKnifeSeedT = std::clamp(nc.skinKnifeSeedT, 0, 1000);
        const Skins::WeaponInfo* gw = cat.WeaponByKey("gloves");
        const int gloveWeaponId = gw ? gw->id : 35;
        if (gloveWeaponId >= 0 && gloveWeaponId < Skins::kWeaponCount) {
            const int finish = nc.skinSelections[gloveWeaponId];
            const int family = Skins::GloveTypeForSynthetic(finish);
            if (family > 0) {
                if (nc.skinGloveType == 0) nc.skinGloveType = family;
                else if (nc.skinGloveType != family) nc.skinSelections[gloveWeaponId] = 0;
            }
        }
        if (nc.skinsWeaponSelected < 0 || nc.skinsWeaponSelected >= Skins::kWeaponCount)
            nc.skinsWeaponSelected = 0;
    }
    ClampHudLayout(nc.hudLayout);
    nc.watermarkNick[sizeof(nc.watermarkNick) - 1] = '\0';
    nc.triggerFireMode = (nc.triggerFireMode == 1) ? 1 : 0;
    nc.soundEspStyle = std::clamp(nc.soundEspStyle, 0, 2);
    nc.soundEspRingCount = std::clamp(nc.soundEspRingCount, 1, 3);
    if (!std::isfinite(nc.soundEspFadeIn) || nc.soundEspFadeIn < 0.f) nc.soundEspFadeIn = 0.12f;
    if (!std::isfinite(nc.soundEspStartScale) || nc.soundEspStartScale <= 0.f) nc.soundEspStartScale = 0.35f;
    if (!std::isfinite(nc.soundEspEndScale) || nc.soundEspEndScale <= nc.soundEspStartScale) nc.soundEspEndScale = 1.25f;
    if (!std::isfinite(nc.soundEspStagger) || nc.soundEspStagger <= 0.f) nc.soundEspStagger = 0.08f;
    nc.soundEspFadeIn = std::clamp(nc.soundEspFadeIn, 0.001f, 2.f);
    nc.soundEspStartScale = std::clamp(nc.soundEspStartScale, 0.01f, 4.f);
    nc.soundEspEndScale = std::clamp(nc.soundEspEndScale, 0.02f, 6.f);
    nc.soundEspStagger = std::clamp(nc.soundEspStagger, 0.001f, 2.f);
    nc.espHealthPlacement = EspHealthLeft; // placement removed: position is dragged in preview
    nc.espHealthStyle = SanitizeHealthStyle(nc.espHealthStyle);
    for (int i = 0; i < 5; ++i)
        for (int c = 0; c < 4; ++c) {
            if (!std::isfinite(nc.grenadeColors[i][c])) nc.grenadeColors[i][c] = 1.f;
            nc.grenadeColors[i][c] = std::clamp(nc.grenadeColors[i][c], 0.f, 1.f);
        }
    for (int p = 0; p < OverlayConfig::kWeaponCount; ++p) {
        auto& tw = nc.triggerWeapons[p];
        if (!std::isfinite(tw.sprayHoldMs)) tw.sprayHoldMs = 400.f;
        tw.sprayHoldMs = std::clamp(tw.sprayHoldMs, 50.f, 2000.f);
    }

    // ---- AI runtime sanitization (section 10) ----
    nc.aiAimMode = std::clamp(nc.aiAimMode, 0, 2);
    nc.aiRecoilMode = std::clamp(nc.aiRecoilMode, 0, 2);
    nc.aiTriggerMode = std::clamp(nc.aiTriggerMode, 0, 2);
    if (!std::isfinite(nc.aimReactionMs)) nc.aimReactionMs = 90.f;
    nc.aimReactionMs = std::clamp(nc.aimReactionMs, 0.f, 500.f);
    if (!std::isfinite(nc.aimJitterDeg)) nc.aimJitterDeg = 0.04f;
    nc.aimJitterDeg = std::clamp(nc.aimJitterDeg, 0.f, 1.f);
    if (!std::isfinite(nc.aimReacquireMs)) nc.aimReacquireMs = 250.f;
    nc.aimReacquireMs = std::clamp(nc.aimReacquireMs, 0.f, 1500.f);
    auto clamp01 = [](float& v, float defVal) {
        if (!std::isfinite(v)) v = defVal;
        v = std::clamp(v, 0.f, 1.f);
    };
    clamp01(nc.aiAimBlend, 0.5f);
    clamp01(nc.aiRecoilBlend, 0.5f);
    clamp01(nc.aiTriggerThreshold, 0.5f);
    auto sanitizeId = [](char* s, std::size_t sz, const char* fallback) {
        if (!s || sz == 0) return;
        s[sz - 1] = '\0';
        // Keep model/style ids printable and compact; empty falls back.
        for (std::size_t i = 0; i < std::strlen(s); ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (c < 0x20 || c == 0x7F || c == ' ' || c == '/' || c == '\\') s[i] = '_';
        }
        if (s[0] == '\0' && fallback) std::snprintf(s, sz, "%s", fallback);
    };
    sanitizeId(nc.aiAimModelId, sizeof(nc.aiAimModelId), "default_aim");
    sanitizeId(nc.aiRecoilModelId, sizeof(nc.aiRecoilModelId), "default_recoil");
    sanitizeId(nc.aiTriggerModelId, sizeof(nc.aiTriggerModelId), "default_trigger");
    sanitizeId(nc.aiAimModelHash, sizeof(nc.aiAimModelHash), "");
    sanitizeId(nc.aiRecoilModelHash, sizeof(nc.aiRecoilModelHash), "");
    sanitizeId(nc.aiTriggerModelHash, sizeof(nc.aiTriggerModelHash), "");
    sanitizeId(nc.aiStyleId, sizeof(nc.aiStyleId), "average_pro");
    nc.aiStreamQualityCap = std::clamp(nc.aiStreamQualityCap, 360, 2160);
    nc.aiStreamBufferMb = std::clamp(nc.aiStreamBufferMb, 8, 1024);
    if (!std::isfinite(nc.aiCalibFovDeg)) nc.aiCalibFovDeg = 90.f;
    nc.aiCalibFovDeg = std::clamp(nc.aiCalibFovDeg, 30.f, 120.f);
    if (!std::isfinite(nc.aiCalibSensitivity) || nc.aiCalibSensitivity <= 0.f)
        nc.aiCalibSensitivity = 1.f;
    nc.aiCalibSensitivity = std::clamp(nc.aiCalibSensitivity, 0.05f, 20.f);
    nc.aiComputeDevice = (nc.aiComputeDevice == 1) ? 1 : 0;
    nc.aiThreads = std::clamp(nc.aiThreads, 1, 32);
    nc.miscSubTab = SanitizeMiscSubTab(nc.miscSubTab);

    out = nc;
    if (error) error->clear();
    return true;
}

// ---- SLZ1 share code ----------------------------------------------------------------

namespace {

std::string RleEncode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    std::size_t i = 0;
    while (i < in.size()) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        std::size_t run = 1;
        while (i + run < in.size() && run < 255 &&
               static_cast<unsigned char>(in[i + run]) == c) ++run;
        out.push_back(static_cast<char>(run));
        out.push_back(static_cast<char>(c));
        i += run;
    }
    return out;
}

bool RleDecode(const std::string& in, std::string& out, std::string& err) {
    out.clear();
    out.reserve(in.size());
    if (in.size() % 2 != 0) { err = "corrupted compressed payload"; return false; }
    for (std::size_t i = 0; i + 1 < in.size(); i += 2) {
        const unsigned char count = static_cast<unsigned char>(in[i]);
        if (count == 0) { err = "corrupted compressed payload (zero run)"; return false; }
        out.append(count, in[i + 1]);
        if (out.size() > 512 * 1024) { err = "corrupted compressed payload (too large)"; return false; }
    }
    return true;
}

uint32_t Fnv1a(const std::string& data) {
    uint32_t h = 2166136261u;
    for (unsigned char c : data) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

const char kBase32Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

std::string Base32Encode(const std::string& data) {
    std::string out;
    out.reserve((data.size() + 4) / 5 * 8);
    int bits = 0;
    uint32_t val = 0;
    for (unsigned char c : data) {
        val = (val << 8) | c;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out.push_back(kBase32Alphabet[(val >> bits) & 31]);
        }
    }
    if (bits > 0) out.push_back(kBase32Alphabet[(val << (5 - bits)) & 31]);
    return out;
}

int Base32Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a';
    if (c >= '2' && c <= '7') return c - '2' + 26;
    return -1;
}

bool Base32Decode(const std::string& s, std::string& out) {
    out.clear();
    uint32_t val = 0;
    int bits = 0;
    for (char ch : s) {
        if (ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t') continue;
        const int d = Base32Value(ch);
        if (d < 0) return false;
        val = (val << 5) | static_cast<uint32_t>(d);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((val >> bits) & 0xFF));
        }
    }
    if (bits > 0) {
        // Remaining bits must be padding zeros.
        if ((val & ((1u << bits) - 1u)) != 0) return false;
    }
    return true;
}

} // namespace

std::string ConfigChecksumHex(const std::string& text) {
    uint32_t h = Fnv1a(text);
    char b[16];
    std::snprintf(b, sizeof(b), "%08x", h);
    return b;
}

std::string ConfigShortCode(const std::string& fullCode) {
    std::string s = Trim(fullCode);
    if (s.size() >= 5 && s.compare(0, 5, "SLZ1-") == 0) s = s.substr(5);
    std::string out;
    out.reserve(static_cast<std::size_t>(kConfigShortCodeLen));
    for (char ch : s) {
        const int d = Base32Value(ch);
        if (d < 0) continue;
        out.push_back(kBase32Alphabet[d]);
        if (static_cast<int>(out.size()) == kConfigShortCodeLen) break;
    }
    while (static_cast<int>(out.size()) < kConfigShortCodeLen) out.push_back('A');
    return out;
}

std::string EncodeConfigCode(const OverlayConfig& cfg) {
    const std::string raw = SerializeConfig(cfg);
    const std::string comp = RleEncode(raw);
    const uint32_t checksum = Fnv1a(comp);
    std::string payload;
    payload.reserve(5 + comp.size());
    payload.push_back(static_cast<char>(kConfigSchemaVersion));
    payload.push_back(static_cast<char>(checksum & 0xFF));
    payload.push_back(static_cast<char>((checksum >> 8) & 0xFF));
    payload.push_back(static_cast<char>((checksum >> 16) & 0xFF));
    payload.push_back(static_cast<char>((checksum >> 24) & 0xFF));
    payload += comp;
    return "SLZ1-" + Base32Encode(payload);
}

CodecStatus DecodeConfigCode(const std::string& code, OverlayConfig& out, std::string& error) {
    error.clear();
    std::string s = Trim(code);
    if (s.size() < 5 || s.compare(0, 5, "SLZ1-") != 0) {
        error = "unsupported or missing SLZ1- prefix";
        return CodecStatus::BadPrefix;
    }
    const std::string body = s.substr(5);
    std::string payload;
    if (!Base32Decode(body, payload) || payload.size() < 5) {
        error = "damaged code (base32 alphabet or length)";
        return CodecStatus::BadBase32;
    }
    const int version = static_cast<unsigned char>(payload[0]);
    if (version > kConfigSchemaVersion) {
        error = "unsupported config version " + std::to_string(version) +
                " (this build supports up to " + std::to_string(kConfigSchemaVersion) + ")";
        return CodecStatus::UnsupportedVersion;
    }
    if (version < 1) {
        error = "invalid config version in code";
        return CodecStatus::UnsupportedVersion;
    }
    const uint32_t stored = static_cast<unsigned char>(payload[1]) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(payload[2])) << 8) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(payload[3])) << 16) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(payload[4])) << 24);
    const std::string comp = payload.substr(5);
    const uint32_t actual = Fnv1a(comp);
    if (stored != actual) {
        error = "checksum mismatch (code was damaged or truncated)";
        return CodecStatus::Checksum;
    }
    std::string raw;
    std::string rleErr;
    if (!RleDecode(comp, raw, rleErr)) {
        error = rleErr;
        return CodecStatus::CorruptPayload;
    }
    std::string parseErr;
    if (!ParseConfigText(raw, out, &parseErr)) {
        error = "corrupted config fields: " + parseErr;
        return CodecStatus::ParseError;
    }
    return CodecStatus::Ok;
}

const char* CodecStatusName(CodecStatus st) {
    switch (st) {
    case CodecStatus::Ok: return "ok";
    case CodecStatus::BadPrefix: return "bad_prefix";
    case CodecStatus::BadBase32: return "bad_base32";
    case CodecStatus::UnsupportedVersion: return "unsupported_version";
    case CodecStatus::Checksum: return "checksum_mismatch";
    case CodecStatus::CorruptPayload: return "corrupt_payload";
    case CodecStatus::ParseError: return "parse_error";
    }
    return "unknown";
}

bool EncodeConfigCodeFromText(const std::string& text, std::string& outCode) {
    OverlayConfig tmp{};
    std::string err;
    if (!ParseConfigText(text, tmp, &err)) return false;
    outCode = EncodeConfigCode(tmp);
    return true;
}

bool DecodeConfigCodeToText(const std::string& code, std::string& outText, std::string& error) {
    OverlayConfig tmp{};
    if (DecodeConfigCode(code, tmp, error) != CodecStatus::Ok) return false;
    outText = SerializeConfig(tmp);
    return true;
}

} // namespace Silenzio
