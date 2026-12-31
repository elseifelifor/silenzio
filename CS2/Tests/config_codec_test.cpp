// Checks for Config/ConfigCodec: canonical serialization, migrations, SLZ1 codes.
#include <cmath>
#include <cstdio>
#include <string>
#include "Silenzio/Config/ConfigCodec.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/Skins/AgentCatalog.h"

using namespace Silenzio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    // Round trip + deterministic serialization; UI-only fields are excluded.
    OverlayConfig a;
    a.aimbotEnabled = true;
    a.aimVariant = 1;
    a.aimbotSmooth = 7.5f;
    a.triggerMaster = true;
    a.triggerWeapons[WeaponProfiles::kAk47].sticky = true;
    a.triggerWeapons[WeaponProfiles::kAk47].delayBeforeMs = 25.f;
    a.rcsWeapons[WeaponProfiles::kAk47].strengthX = 55.f;
    a.trustedMode = true;
    a.showWatermark = true;
    a.hudLiquidGlass = true;
    a.liquidGlassMenu = true;
    a.hudLayout[0] = { 0.25f, 0.5f };
    a.bindEspOnlyVisible = { 'V', BindMode::Toggle };
    const std::string text1 = SerializeConfig(a);
    CHECK(text1.find("cfgVersion 10") != std::string::npos);
    // Skins defaults: off, CT preview, no selections; UI-only fields excluded.
    CHECK(text1.find("skinsEnabled 0") != std::string::npos);

    OverlayConfig b;
    b.aimbotEnabled = true;
    b.aimVariant = 1;
    b.aimbotSmooth = 7.5f;
    b.triggerMaster = true;
    b.triggerWeapons[WeaponProfiles::kAk47].sticky = true;
    b.triggerWeapons[WeaponProfiles::kAk47].delayBeforeMs = 25.f;
    b.rcsWeapons[WeaponProfiles::kAk47].strengthX = 55.f;
    b.trustedMode = true;
    b.showWatermark = true;
    b.hudLiquidGlass = true;
    b.liquidGlassMenu = true;
    b.hudLayout[0] = { 0.25f, 0.5f };
    b.bindEspOnlyVisible = { 'V', BindMode::Toggle };
    b.activeTab = 5;
    b.visualSubTab = 4;
    b.showMenu = false;
    const std::string text2 = SerializeConfig(b);
    CHECK(text1 == text2);
    CHECK(EncodeConfigCode(a) == EncodeConfigCode(b));

    // Navigating the UI shouldn't dirty the config, but manual saves still
    // round-trip the existing navigation fields and autosave preference.
    b.weaponSelected = WeaponProfiles::kMp9;
    b.miscSubTab = 2;
    b.skinPreviewTeam = Skins::kTeamT;
    CHECK(SerializeConfigForComparison(a) == SerializeConfigForComparison(b));
    OverlayConfig navigation;
    CHECK(ParseConfigText(SerializeConfig(b), navigation));
    CHECK(navigation.weaponSelected == b.weaponSelected);
    CHECK(navigation.miscSubTab == b.miscSubTab);
    CHECK(navigation.skinPreviewTeam == b.skinPreviewTeam);
    b.cfgAutosave = !a.cfgAutosave;
    CHECK(SerializeConfigForComparison(a) != SerializeConfigForComparison(b));
    CHECK(ParseConfigText(SerializeConfig(b), navigation));
    CHECK(navigation.cfgAutosave == b.cfgAutosave);
    b.cfgAutosave = a.cfgAutosave;
    b.aimbotSmooth += 1.f;
    CHECK(SerializeConfigForComparison(a) != SerializeConfigForComparison(b));

    OverlayConfig parsed;
    std::string err;
    CHECK(ParseConfigText(text1, parsed, &err));
    CHECK(parsed.aimbotEnabled && parsed.aimVariant == 1 && parsed.trustedMode && parsed.showWatermark && parsed.hudLiquidGlass);
    {
        OverlayConfig av;
        std::string e;
        CHECK(ParseConfigText("cfgVersion 10\naimVariant 99\n", av, &e));
        CHECK(av.aimVariant == 0);
        CHECK(ParseConfigText("cfgVersion 10\naimVariant 1\n", av, &e));
        CHECK(av.aimVariant == 1);
    }
    CHECK(parsed.liquidGlassMenu);
    CHECK(parsed.triggerMaster);
    CHECK(parsed.triggerWeapons[WeaponProfiles::kAk47].sticky);
    CHECK(parsed.triggerWeapons[WeaponProfiles::kAk47].delayBeforeMs == 25.f);
    CHECK(parsed.rcsWeapons[WeaponProfiles::kAk47].strengthX == 55.f);
    CHECK(parsed.bindEspOnlyVisible.vk == 'V' && parsed.bindEspOnlyVisible.mode == BindMode::Toggle);
    CHECK(SerializeConfig(parsed) == text1);

    // Empty/garbage input is rejected instead of silently importing defaults.
    CHECK(!ParseConfigText("", parsed, &err));
    CHECK(!ParseConfigText("aimbotEnabled 1\n", parsed, &err));
    CHECK(!ParseConfigText("cfgVersion abc\n", parsed, &err));
    CHECK(!ParseConfigText("cfgVersion 4\naimbotSmooth notanumber\n", parsed, &err));
    CHECK(!ParseConfigText("cfgVersion 999\n", parsed, &err));

    // Share code round trip and deterministic output.
    const std::string code = EncodeConfigCode(a);
    CHECK(code.rfind("SLZ1-", 0) == 0);
    OverlayConfig decoded;
    std::string derr;
    CHECK(DecodeConfigCode(code, decoded, derr) == CodecStatus::Ok);
    CHECK(SerializeConfig(decoded) == text1);
    CHECK(EncodeConfigCode(decoded) == code);
    CHECK(decoded.hudLayout[0].nx == 0.25f && decoded.hudLayout[0].ny == 0.5f);
    CHECK(decoded.rcsWeapons[WeaponProfiles::kAk47].strengthX == 55.f);

    // A one-character change in the payload is detected by the checksum.
    {
        std::string bad = code;
        const std::size_t pos = bad.size() - 3;
        bad[pos] = (bad[pos] == 'A') ? 'B' : 'A';
        OverlayConfig out;
        const CodecStatus st = DecodeConfigCode(bad, out, derr);
        CHECK(st == CodecStatus::Checksum || st == CodecStatus::BadBase32);
        CHECK(!derr.empty());
    }
    // Bad prefix / bad characters / unsupported version.
    {
        OverlayConfig out;
        CHECK(DecodeConfigCode("NOPE-AAAA", out, derr) == CodecStatus::BadPrefix);
        CHECK(CodecStatusName(CodecStatus::BadPrefix) != nullptr);
        CHECK(DecodeConfigCode("SLZ1-!!!", out, derr) == CodecStatus::BadBase32);
        std::string badSchema = code;
        badSchema[5] = 'Z'; // mutate schema byte
        const CodecStatus st = DecodeConfigCode(badSchema, out, derr);
        CHECK(st == CodecStatus::Checksum || st == CodecStatus::UnsupportedVersion ||
              st == CodecStatus::BadBase32 || st == CodecStatus::CorruptPayload);
        CHECK(CodecStatusName(CodecStatus::Checksum) != nullptr);
    }
    // EncodeConfigCodeFromText helper.
    {
        std::string c2;
        CHECK(EncodeConfigCodeFromText(text1, c2) && c2 == code);
        CHECK(!EncodeConfigCodeFromText("garbage", c2));
    }

    // ---- v3 legacy migration: indices 0..13 -> stable ids, boolean gates ignored ----
    {
        OverlayConfig v3;
        v3.aimbotEnabled = true;
        (void)v3;
        std::string legacy =
            "cfgVersion 3\n"
            "weaponSelected 10\n"      // legacy slot 10 = MP9
            "aimbotEnabled 1\n"
            "triggerMaster 1\n"
            "trig10_enabled 0\n"       // ignored gate
            "trig10_useAim 1\n"
            "trig10_sticky 1\n"
            "trig10_delayBefore 15\n"
            "trig10_delayAfter 60\n"
            "rcs10_enabled 0\n"        // ignored gate
            "rcs10_strengthX 42\n"
            "rcs10_strengthY 77\n"
            "rcs10_startBullet 3\n"
            "trig1_sticky 1\n";        // legacy slot 1 = AK-47
        OverlayConfig out;
        CHECK(ParseConfigText(legacy, out, &err));
        CHECK(out.weaponSelected == WeaponProfiles::kMp9);
        CHECK(out.triggerWeapons[WeaponProfiles::kMp9].useAim);
        CHECK(out.triggerWeapons[WeaponProfiles::kMp9].sticky);
        CHECK(out.triggerWeapons[WeaponProfiles::kMp9].delayBeforeMs == 15.f);
        CHECK(out.triggerWeapons[WeaponProfiles::kMp9].delayAfterMs == 60.f);
        CHECK(out.rcsWeapons[WeaponProfiles::kMp9].strengthX == 42.f);
        CHECK(out.rcsWeapons[WeaponProfiles::kMp9].strengthY == 77.f);
        CHECK(out.rcsWeapons[WeaponProfiles::kMp9].startBullet == 3);
        CHECK(out.triggerWeapons[WeaponProfiles::kAk47].sticky);
        // A profile not present in v3 keeps defaults.
        CHECK(!out.triggerWeapons[WeaponProfiles::kP90].sticky);
        // v3 saved slot 11 was the single shotgun slot; migrates to individual shotguns.
        std::string legacyShot = "cfgVersion 3\nweaponSelected 11\ntrig11_sticky 1\n";
        OverlayConfig so;
        CHECK(ParseConfigText(legacyShot, so, &err));
        CHECK(so.weaponSelected == WeaponProfiles::kNova);
        CHECK(so.triggerWeapons[WeaponProfiles::kNova].sticky);
        CHECK(so.triggerWeapons[WeaponProfiles::kXm1014].sticky);
        // Per-weapon Aimbot profiles are serialized in v5 and inherit legacy globals.
        std::string legacyAim = "cfgVersion 4\naimbotSmooth 6.5\naimbotFov 4.5\naimbotTargetSwitchDelay 120\n";
        OverlayConfig ao;
        CHECK(ParseConfigText(legacyAim, ao, &err));
        CHECK(ao.aimWeapons[WeaponProfiles::kAk47].smooth == 6.5f);
        CHECK(ao.aimWeapons[WeaponProfiles::kAk47].fov == 4.5f);
        CHECK(ao.aimWeapons[WeaponProfiles::kAwp].targetSwitchDelay == 120.f);
        ao.aimWeapons[WeaponProfiles::kAwp].smooth = 11.25f;
        ao.aimWeapons[WeaponProfiles::kAwp].hitboxMask = 3;
        OverlayConfig aimAgain;
        const std::string aimText = SerializeConfig(ao);
        CHECK(ParseConfigText(aimText, aimAgain, &err));
        CHECK(aimAgain.aimWeapons[WeaponProfiles::kAwp].smooth == 11.25f);
        CHECK(aimAgain.aimWeapons[WeaponProfiles::kAwp].hitboxMask == 3);
        // v4 stores stable keys and preserves values.
        const std::string v4text = SerializeConfig(out);
        OverlayConfig again;
        CHECK(ParseConfigText(v4text, again, &err));
        CHECK(again.triggerWeapons[WeaponProfiles::kMp9].sticky);
        CHECK(again.rcsWeapons[WeaponProfiles::kMp9].strengthX == 42.f);
    }

    // ---- AI runtime fields + miscSubTab (sections 10/11) ----
    {
        OverlayConfig ai;
        ai.aiAimEnabled = true;
        ai.aiRecoilEnabled = true;
        ai.aiTriggerEnabled = true;
        ai.aiAimMode = 2;
        ai.aiRecoilMode = 1;
        ai.aiAimBlend = 0.35f;
        ai.aiRecoilBlend = 0.75f;
        ai.aiTriggerThreshold = 0.62f;
        std::snprintf(ai.aiAimModelId, sizeof(ai.aiAimModelId), "pro_aim_v2");
        std::snprintf(ai.aiAimModelHash, sizeof(ai.aiAimModelHash), "a1b2c3d4");
        std::snprintf(ai.aiStyleId, sizeof(ai.aiStyleId), "s1mple");
        ai.aiRecordSelf = true;
        ai.aiAutoTrain = true;
        ai.aiAutoPromote = false;
        ai.aiStreamQualityCap = 1080;
        ai.aiStreamBufferMb = 128;
        ai.aiKeepFeaturesInMemory = false;
        ai.aiShadowMode = true;
        ai.aiCalibrated = true;
        ai.aiCalibFovDeg = 95.f;
        ai.aiCalibSensitivity = 1.6f;
        ai.aiComputeDevice = 1;
        ai.aiThreads = 4;
        ai.knifeBot = true;
        ai.zeusBot = true;
        ai.autoAcceptMatch = true;
        ai.cancelMatchButton = true;
        ai.miscSubTab = 1;
        const std::string text = SerializeConfig(ai);
        // No video links or raw weights can ever appear in the config/share text.
        CHECK(text.find("http://") == std::string::npos);
        CHECK(text.find("https://") == std::string::npos);
        CHECK(text.find("aiAimModelId pro_aim_v2") != std::string::npos);
        CHECK(text.find("aiAimModelHash a1b2c3d4") != std::string::npos);
        CHECK(text.find("aiStyleId s1mple") != std::string::npos);
        CHECK(text.find("miscSubTab 1") != std::string::npos);
        OverlayConfig out;
        std::string e;
        CHECK(ParseConfigText(text, out, &e));
        CHECK(out.aiAimEnabled && out.aiRecoilEnabled && out.aiTriggerEnabled);
        CHECK(out.aiAimMode == 2 && out.aiRecoilMode == 1);
        CHECK(out.aiAimBlend == 0.35f && out.aiRecoilBlend == 0.75f);
        CHECK(out.aiTriggerThreshold == 0.62f);
        CHECK(std::string(out.aiAimModelId) == "pro_aim_v2");
        CHECK(std::string(out.aiAimModelHash) == "a1b2c3d4");
        CHECK(std::string(out.aiStyleId) == "s1mple");
        CHECK(out.aiRecordSelf && out.aiAutoTrain && !out.aiAutoPromote);
        CHECK(out.aiStreamQualityCap == 1080 && out.aiStreamBufferMb == 128);
        CHECK(!out.aiKeepFeaturesInMemory && out.aiShadowMode && out.aiCalibrated);
        CHECK(out.aiCalibFovDeg == 95.f && out.aiCalibSensitivity == 1.6f);
        CHECK(out.aiComputeDevice == 1 && out.aiThreads == 4);
        CHECK(out.knifeBot && out.zeusBot && out.autoAcceptMatch && out.cancelMatchButton);
        CHECK(out.miscSubTab == 1);
        // Out-of-range values are sanitized.
        const std::string bad =
            "cfgVersion 10\n"
            "miscSubTab 99\n"
            "aiAimMode 7\n"
            "aiRecoilMode -3\n"
            "aiAimBlend 5\n"
            "aiRecoilBlend -2\n"
            "aiTriggerThreshold 9\n"
            "aiStreamQualityCap 50\n"
            "aiStreamBufferMb 99999\n"
            "aiThreads 0\n"
            "aiCalibFovDeg 999\n"
            "aiCalibSensitivity -1\n"
            "aiAimModelId \n"
            "aiStyleId \n";
        OverlayConfig clamped;
        CHECK(ParseConfigText(bad, clamped, &e));
        CHECK(clamped.miscSubTab == 0);
        CHECK(clamped.aiAimMode >= 0 && clamped.aiAimMode <= 2);
        CHECK(clamped.aiRecoilMode >= 0 && clamped.aiRecoilMode <= 2);
        CHECK(clamped.aiAimBlend >= 0.f && clamped.aiAimBlend <= 1.f);
        CHECK(clamped.aiRecoilBlend >= 0.f && clamped.aiRecoilBlend <= 1.f);
        CHECK(clamped.aiTriggerThreshold >= 0.f && clamped.aiTriggerThreshold <= 1.f);
        CHECK(clamped.aiStreamQualityCap == 360);
        CHECK(clamped.aiStreamBufferMb == 1024);
        CHECK(clamped.aiThreads >= 1);
        CHECK(clamped.aiCalibFovDeg <= 120.f && clamped.aiCalibFovDeg >= 30.f);
        CHECK(clamped.aiCalibSensitivity > 0.f);
        CHECK(std::string(clamped.aiAimModelId) == "default_aim");
        CHECK(std::string(clamped.aiStyleId) == "average_pro");
        // Old v9 configs load with AI defaults and miscSubTab 0.
        OverlayConfig legacyAi;
        CHECK(ParseConfigText("cfgVersion 9\naimbotEnabled 1\n", legacyAi, &e));
        CHECK(!legacyAi.aiAimEnabled && !legacyAi.aiTriggerEnabled);
        CHECK(legacyAi.miscSubTab == 0);
        CHECK(std::string(legacyAi.aiStyleId) == "average_pro");
        // Share code keeps model id/hash but not weights or video links.
        const std::string aiCode = EncodeConfigCode(ai);
        OverlayConfig aiDec;
        std::string de;
        CHECK(DecodeConfigCode(aiCode, aiDec, de) == CodecStatus::Ok);
        CHECK(std::string(aiDec.aiAimModelId) == "pro_aim_v2");
        CHECK(std::string(aiDec.aiAimModelHash) == "a1b2c3d4");
        CHECK(aiDec.miscSubTab == 1);
    }

    // ---- Skins: team, accessories and agent (character) selections ----
    {
        OverlayConfig sk;
        sk.skinPreviewTeam = Skins::kTeamT;
        sk.skinAgentCT = 5;
        sk.skinAgentT = 7;
        const std::string txt = SerializeConfig(sk);
        OverlayConfig out;
        std::string e;
        CHECK(ParseConfigText(txt, out, &e));
        CHECK(out.skinPreviewTeam == Skins::kTeamT);
        CHECK(out.skinAgentCT == 5 && out.skinAgentT == 7);
        CHECK(out.skinSelections[Skins::kWeaponCount - 1] == 0);
        // Out-of-range agent indices are clamped into the local agent lists.
        CHECK(ParseConfigText("cfgVersion 10\nskinAgentCT 9999\nskinAgentT -50\n", out, &e));
        CHECK(out.skinAgentCT >= 0 &&
              out.skinAgentCT < Silenzio::Skins::AgentsForTeamCount(Silenzio::Skins::kTeamCT));
        CHECK(out.skinAgentT >= 0 &&
              out.skinAgentT < Silenzio::Skins::AgentsForTeamCount(Silenzio::Skins::kTeamT));
    }

    // ---- Ported visual config: material chams, removals, glow, kill fx, world ESP, widgets ----
    {
        OverlayConfig v;
        v.matChamsEnabled = true;
        v.matChams[0].visibleMaterial = 2;
        v.matChams[0].hiddenMaterial = 1;
        v.matChams[0].visibleEnabled = true;
        v.matChams[0].visibleColor[0] = 0.1f;
        v.matChams[0].hiddenEnabled = true;
        v.matChams[0].hiddenColor[1] = 0.2f;
        v.matChams[5].visibleMaterial = 3;
        v.noSmoke = true; v.noScopeOverlay = true; v.noScopeBlur = true;
        v.glowBomb = true; v.glowItems = true; v.glowUtility = true;
        v.glowDroppedBomb = true; v.glowThrown = true;
        v.flashMaxAlpha = 20.f;
        v.killEffects = true; v.killEffect = 13; v.killEffectGravity = 0.5f;
        v.hitmarkerWorld = true; v.hitmarkerDamage = true;
        v.hitmarkerDuration = 0.7f; v.hitmarkerSize = 14.f;
        v.selfEffect = true; v.selfEffectIndex = 7;
        v.worldEspGrenades = true; v.worldEspGrenadeTrails = false; v.worldEspGrenadeTimers = false;
        v.worldEspGrenadeLanding = false; v.worldEspGrenadeSmokeArea = false;
        v.worldEspGrenadeFireArea = false; v.worldEspGrenadeNames = false;
        v.worldEspItems = true; v.worldEspItemWeapons = false; v.worldEspItemUtility = false;
        v.worldEspItemBomb = false; v.worldEspItemKits = false;
        v.worldEspItemNames = false; v.worldEspItemAmmo = false;
        v.velocityGraph = true; v.velocitySampleRate = 20; v.velocitySampleLength = 3.f;
        v.velocityPosX = 123.f; v.velocityPosY = 45.f;
        v.radarOverlay = true; v.radarOverlayNoRotate = true; v.radarOverlayTeam = false;
        v.radarOverlayRange = 1500.f; v.radarPosX = 500.f; v.radarPosY = 60.f;
        v.skinWear[3] = 0.12f; v.skinSeed[3] = 777;
        v.viewFovEnabled = true; v.viewFov = 110;
        v.viewThirdPerson = true; v.viewThirdPersonKey = 86;
        v.viewThirdPersonMode = 1; v.viewThirdPersonScopedOff = false;
        v.viewmodelEnabled = true; v.viewmodelFov = 75.f;
        v.viewmodelX = 1.5f; v.viewmodelY = -2.5f; v.viewmodelZ = 3.5f;
        v.featBinds[static_cast<int>(FeatBind::EspBox)] = { 'F', BindMode::Toggle };
        v.skinKnifeType = 507; v.skinGloveType = 5034;
        const std::string txt = SerializeConfig(v);
        OverlayConfig out;
        std::string e;
        CHECK(ParseConfigText(txt, out, &e));
        CHECK(out.matChamsEnabled && out.matChams[0].visibleMaterial == 2 &&
              out.matChams[0].hiddenMaterial == 1 &&
              out.matChams[0].visibleEnabled && out.matChams[0].hiddenEnabled);
        CHECK(std::fabs(out.matChams[0].visibleColor[0] - 0.1f) < 0.01f);
        CHECK(std::fabs(out.matChams[0].hiddenColor[1] - 0.2f) < 0.01f);
        CHECK(out.matChams[5].visibleMaterial == 3);
        CHECK(out.noSmoke && out.noScopeOverlay && out.noScopeBlur && out.flashMaxAlpha == 20.f);
        CHECK(out.glowBomb && out.glowItems && out.glowUtility && out.glowDroppedBomb && out.glowThrown);
        CHECK(out.killEffects && out.killEffect == 13 && std::fabs(out.killEffectGravity - 0.5f) < 0.001f);
        CHECK(out.hitmarkerWorld && out.hitmarkerDamage &&
              std::fabs(out.hitmarkerDuration - 0.7f) < 0.001f && out.hitmarkerSize == 14.f);
        CHECK(out.selfEffect && out.selfEffectIndex == 7);
        CHECK(out.worldEspGrenades && !out.worldEspGrenadeTrails && !out.worldEspGrenadeTimers &&
              !out.worldEspGrenadeLanding && !out.worldEspGrenadeSmokeArea &&
              !out.worldEspGrenadeFireArea && !out.worldEspGrenadeNames);
        CHECK(out.worldEspItems && !out.worldEspItemWeapons && !out.worldEspItemUtility &&
              !out.worldEspItemBomb && !out.worldEspItemKits &&
              !out.worldEspItemNames && !out.worldEspItemAmmo);
        CHECK(out.velocityGraph && out.velocitySampleRate == 20 &&
              std::fabs(out.velocitySampleLength - 3.f) < 0.001f);
        CHECK(std::fabs(out.velocityPosX - 123.f) < 0.01f && std::fabs(out.velocityPosY - 45.f) < 0.01f);
        CHECK(out.radarOverlay && out.radarOverlayNoRotate && !out.radarOverlayTeam &&
              std::fabs(out.radarOverlayRange - 1500.f) < 0.01f);
        CHECK(std::fabs(out.radarPosX - 500.f) < 0.01f && std::fabs(out.radarPosY - 60.f) < 0.01f);
        CHECK(std::fabs(out.skinWear[3] - 0.12f) < 0.001f && out.skinSeed[3] == 777);
        CHECK(out.viewFovEnabled && out.viewFov == 110 && out.viewThirdPerson);
        CHECK(out.viewThirdPersonKey == 86 && out.viewThirdPersonMode == 1 && !out.viewThirdPersonScopedOff);
        CHECK(out.viewmodelEnabled && std::fabs(out.viewmodelFov - 75.f) < 0.001f);
        CHECK(std::fabs(out.viewmodelX - 1.5f) < 0.001f && std::fabs(out.viewmodelY + 2.5f) < 0.001f &&
              std::fabs(out.viewmodelZ - 3.5f) < 0.001f);
        CHECK(out.featBinds[static_cast<int>(FeatBind::EspBox)].vk == 'F' &&
              out.featBinds[static_cast<int>(FeatBind::EspBox)].mode == BindMode::Toggle);
        CHECK(out.skinKnifeType == 507 && out.skinGloveType == 5034);

        // Out-of-range values are clamped.
        const std::string bad =
            "cfgVersion 10\n"
            "matChams0_material 99\n"
            "killEffect 99\n"
            "killEffectGravity 9\n"
            "hitmarkerDuration 99\n"
            "hitmarkerSize 9999\n"
            "selfEffectIndex -5\n"
            "flashMaxAlpha 9999\n"
            "velocitySampleRate 999\n"
            "velocitySampleLength 999\n"
            "radarOverlayRange 99999\n"
            "skinSeed_1 99999\n"
            "skinWear_1 9\n"
            "viewFov 999\n"
            "viewThirdPersonKey 9999\n"
            "viewThirdPersonMode 9\n"
            "viewmodelFov 5\n"
            "viewmodelX -999\n"
            "viewmodelY 999\n";
        OverlayConfig cl;
        CHECK(ParseConfigText(bad, cl, &e));
        CHECK(cl.matChams[0].visibleMaterial >= 0 && cl.matChams[0].visibleMaterial <= 5);
        // Legacy single-style key migrates into both visible and hidden styles.
        {
            OverlayConfig legacy;
            CHECK(ParseConfigText("cfgVersion 10\nmatChams0_material 2\n", legacy, &e));
            CHECK(legacy.matChams[0].visibleMaterial == 2 && legacy.matChams[0].hiddenMaterial == 2);
        }
        // Per-weapon enable switches default on and round-trip.
        {
            OverlayConfig pw;
            pw.aimWeapons[WeaponProfiles::kAwp].enabled = false;
            pw.triggerWeapons[WeaponProfiles::kAk47].enabled = false;
            pw.rcsWeapons[WeaponProfiles::kM4A4].enabled = false;
            const std::string ptxt = SerializeConfig(pw);
            OverlayConfig pout;
            CHECK(ParseConfigText(ptxt, pout, &e));
            CHECK(!pout.aimWeapons[WeaponProfiles::kAwp].enabled);
            CHECK(pout.aimWeapons[WeaponProfiles::kAk47].enabled);
            CHECK(!pout.triggerWeapons[WeaponProfiles::kAk47].enabled);
            CHECK(pout.triggerWeapons[WeaponProfiles::kAwp].enabled);
            CHECK(!pout.rcsWeapons[WeaponProfiles::kM4A4].enabled);
            CHECK(pout.rcsWeapons[WeaponProfiles::kAk47].enabled);
        }
        CHECK(cl.killEffect >= 0 && cl.killEffect <= 16);
        CHECK(cl.killEffectGravity >= -1.f && cl.killEffectGravity <= 1.f);
        CHECK(cl.hitmarkerDuration >= 0.1f && cl.hitmarkerDuration <= 2.f);
        CHECK(cl.hitmarkerSize >= 1.f && cl.hitmarkerSize <= 80.f);
        CHECK(cl.selfEffectIndex >= 0 && cl.selfEffectIndex <= 12);
        CHECK(cl.flashMaxAlpha >= 0.f && cl.flashMaxAlpha <= 255.f);
        CHECK(cl.velocitySampleRate >= 5 && cl.velocitySampleRate <= 120);
        CHECK(cl.velocitySampleLength >= 1.f && cl.velocitySampleLength <= 30.f);
        CHECK(cl.radarOverlayRange >= 200.f && cl.radarOverlayRange <= 8000.f);
        CHECK(cl.skinSeed[1] >= 0 && cl.skinSeed[1] <= 1000);
        CHECK(cl.skinWear[1] >= 0.f && cl.skinWear[1] <= 1.f && cl.skinWear[1] == 1.f);
        CHECK(cl.viewFov >= 60 && cl.viewFov <= 140);
        CHECK(cl.viewThirdPersonKey >= 0 && cl.viewThirdPersonKey <= 255);
        CHECK(cl.viewThirdPersonMode >= 0 && cl.viewThirdPersonMode <= 2);
        CHECK(cl.viewmodelFov >= 40.f && cl.viewmodelFov <= 120.f);
        CHECK(cl.viewmodelX >= -20.f && cl.viewmodelX <= 20.f);
        CHECK(cl.viewmodelY >= -20.f && cl.viewmodelY <= 20.f);
    }

    std::printf(g_fail ? "config_codec_test: %d FAILED\n" : "config_codec_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
