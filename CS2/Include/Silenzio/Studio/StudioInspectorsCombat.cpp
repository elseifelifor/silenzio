#include "Silenzio/Studio/StudioShared.h"

namespace Silenzio {
namespace Studio {

namespace {

// Four mini hitbox checkboxes laid out two per row; writes bits into *mask.
void HitboxMaskChecks(const char* id, int* mask, bool ru) {
    if (!mask) return;
    ImGui::PushID(id ? id : "hb");
    const char* labels[4] = {
        ru ? "Голова" : "Head",
        ru ? "Тело"  : "Body",
        ru ? "Ноги"  : "Legs",
        ru ? "Руки"  : "Arms"
    };
    const int bits[4] = { 1, 2, 4, 8 };
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.f, 4.f));
    for (int i = 0; i < 4; ++i) {
        bool v = (*mask & bits[i]) != 0;
        if (ImGui::Checkbox(labels[i], &v))
            *mask = v ? (*mask | bits[i]) : (*mask & ~bits[i]);
        if (i == 0 || i == 2) ImGui::SameLine();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
}

// Per-feature AI policy: Off / Learn on own games / Play trained model.
void AiPolicyChips(const Host& h, const char* id, bool* enabled, int* mode,
                   bool* recordSelf, bool ru) {
    if (!enabled || !mode) return;
    int s = !*enabled ? 0 : (*mode == 0 ? 1 : 2);
    const char* labels[3] = {
        ru ? "Выкл" : "Off",
        ru ? "Обучение" : "Learn",
        ru ? "Играть" : "Play"
    };
    if (ChipRow(h, id, &s, labels, 3)) {
        if (s == 0) {
            *enabled = false;
        } else if (s == 1) {
            *enabled = true;
            *mode = 0;
            if (recordSelf) *recordSelf = true;
        } else {
            *enabled = true;
            *mode = 1;
        }
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Aimbot inspector
// ---------------------------------------------------------------------------

void InspectAim(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Аимбот", "Aimbot"));
    h.Toggle(TR(h, "Включить", "Enable"), &cfg.aimbotEnabled, nullptr, &cfg.aimBind);

    {
        int variant = std::clamp(cfg.aimVariant, 0, 1);
        const char* labels[2] = {
            TR(h, "Как сейчас", "Classic"),
            TR(h, "Помощь в доводке", "Aim assist")
        };
        if (ChipRow(h, "aim_variant", &variant, labels, 2))
            cfg.aimVariant = variant;
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(TR(h, "Активация", "Activation"));
    {
        int act = static_cast<int>(cfg.aimActivation);
        if (act < 0 || act > 2) act = 0;
        const char* labels[3] = {
            TR(h, "Всегда", "Always"),
            TR(h, "По кнопке", "On key"),
            TR(h, "При атаке", "On attack")
        };
        if (ChipRow(h, "aim_activation", &act, labels, 3))
            cfg.aimActivation = static_cast<AimActivation>(std::clamp(act, 0, 2));
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(TR(h, "Кость цели", "Target bone"));
    {
        int bone = std::clamp(cfg.aimbotBone, 0, 2);
        const char* labels[3] = {
            TR(h, "Ближайшая", "Nearest"),
            TR(h, "Голова", "Head"),
            TR(h, "Тело", "Body")
        };
        if (ChipRow(h, "aim_bone", &bone, labels, 3))
            cfg.aimbotBone = bone;
    }

    SubHeader(TR(h, "Базовые значения", "Defaults"));
    h.SliderF(TR(h, "FOV по умолчанию, °", "Default FOV, deg"),
              &cfg.aimbotFov, 0.5f, 30.f, "%.2f");
    h.SliderF(TR(h, "Плавность по умолчанию", "Default smooth"),
              &cfg.aimbotSmooth, 1.f, 30.f, "%.2f");
    h.SliderF(TR(h, "Смена цели по умолчанию, мс", "Default target switch, ms"),
              &cfg.aimbotTargetSwitchDelay, 0.f, 500.f, "%.0fms");
    ImGui::TextUnformatted(TR(h, "Хитбокс по умолчанию", "Default hitbox"));
    HitboxMaskChecks("aim_def_hb", &cfg.aimbotHitboxMask, h.ru);

    SubHeader(TR(h, "Отображение", "Display"));
    h.Toggle(TR(h, "Показать FOV", "Show FOV"), &cfg.aimbotDrawFov, cfg.accentColor);
    h.Toggle(TR(h, "Показать цель", "Show target"), &cfg.aimbotDrawTarget, cfg.accentColor);
    h.Toggle(TR(h, "Проверка ослепления", "Flash check"), &cfg.aimbotFlashCheck);

    SubHeader(TR(h, "Радиусы хитбоксов (юниты)", "Hitbox radii (units)"));
    h.SliderF(TR(h, "Голова##aimhr", "Head##aimhr"), &cfg.hitHeadRadius, 1.f, 16.f, "%.1f");
    h.SliderF(TR(h, "Тело##aimbr", "Body##aimbr"), &cfg.hitBodyRadius, 2.f, 30.f, "%.1f");
    h.SliderF(TR(h, "Ноги##aimlr", "Legs##aimlr"), &cfg.hitLegsRadius, 1.f, 20.f, "%.1f");
    h.SliderF(TR(h, "Руки##aimar", "Arms##aimar"), &cfg.hitArmsRadius, 1.f, 16.f, "%.1f");

    SubHeader(TR(h, "Гейт видимости", "Visibility gate"));
    h.Toggle(TR(h, "Жёсткий гейт", "Hard gate"), &cfg.gateVisibility);
    ImGui::BeginDisabled(!cfg.gateVisibility);
    h.SliderI(TR(h, "Память, мс", "Memory, ms"), &cfg.gateMemoryMs, 0, 1000, "%d ms");
    h.Toggle(TR(h, "Дым", "Smoke"), &cfg.gateSmoke);
    h.SliderF(TR(h, "Радиус дыма", "Smoke radius"), &cfg.smokeRadius, 40.f, 300.f, "%.0f");
    h.Toggle(TR(h, "Fail-open", "Fail-open"), &cfg.gateFailOpen);
    ImGui::EndDisabled();

    SubHeader(TR(h, "NN ранжирование", "NN ranker"));
    h.Toggle(TR(h, "Включить ранкер", "Enable ranker"), &cfg.nnRanker);
    ImGui::BeginDisabled(!cfg.nnRanker);
    h.SliderF(TR(h, "Порог уверенности", "Confidence"),
              &cfg.nnRankerThreshold, 0.25f, 1.f, "%.2f");
    ImGui::EndDisabled();

    SubHeader(TR(h, "Профиль оружия", "Weapon profile"));
    h.WeaponSelector("studio_aim_weapon", &cfg.weaponSelected, 0.f);
    {
        const int pid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        auto& aw = cfg.aimWeapons[pid];
        ImGui::TextDisabled("%s", WeaponProfiles::Name(pid, h.ru));
        h.Toggle(TR(h, "Включить аим для этого оружия", "Enable aim for this weapon"), &aw.enabled);
        h.SliderF(TR(h, "Плавность профиля", "Profile smooth"), &aw.smooth, 1.f, 30.f, "%.2f");
        h.SliderF(TR(h, "FOV профиля, °", "Profile FOV, deg"), &aw.fov, 0.5f, 30.f, "%.2f");
        h.SliderF(TR(h, "Смена цели профиля, мс", "Profile target switch, ms"),
                  &aw.targetSwitchDelay, 0.f, 500.f, "%.0fms");
        ImGui::TextUnformatted(TR(h, "Хитбокс аима", "Aim hitbox"));
        HitboxMaskChecks("aim_prof_hb", &aw.hitboxMask, h.ru);
    }

    SubHeader(TR(h, "Человечный аим", "Humanized aim"));
    h.Toggle(TR(h, "Человечный аим", "Humanized aim"), &cfg.aimHumanize);
    ImGui::BeginDisabled(!cfg.aimHumanize);
    h.SliderF(TR(h, "Реакция на новую цель, мс", "New-target reaction, ms"),
              &cfg.aimReactionMs, 0.f, 300.f, "%.0f ms");
    h.SliderF(TR(h, "Дрожание прицела, °", "Aim jitter, deg"),
              &cfg.aimJitterDeg, 0.f, 0.3f, "%.2f°");
    h.SliderF(TR(h, "Пауза после потери цели, мс", "Cooldown after target loss, ms"),
              &cfg.aimReacquireMs, 0.f, 1000.f, "%.0f ms");
    ImGui::EndDisabled();

    SubHeader(TR(h, "ИИ-аим", "AI aim"));
    h.Toggle(TR(h, "Включить ИИ-аим", "Enable AI aim"), &cfg.aiAimEnabled);
    AiPolicyChips(h, "aim_ai_mode", &cfg.aiAimEnabled, &cfg.aiAimMode, &cfg.aiRecordSelf, h.ru);
    ImGui::BeginDisabled(!cfg.aiAimEnabled);
    if (cfg.aiAimMode == 2)
        h.SliderF(TR(h, "Сила смешивания##aimblend", "Blend strength##aimblend"),
                  &cfg.aiAimBlend, 0.f, 1.f, "%.2f");
    ImGui::EndDisabled();
}

// ---------------------------------------------------------------------------
// Triggerbot inspector
// ---------------------------------------------------------------------------

void InspectTrigger(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Триггербот", "Triggerbot"));
    h.Toggle(TR(h, "Включить триггербот", "Enable triggerbot"),
             &cfg.triggerMaster, nullptr, &cfg.triggerBind);

    ImGui::Spacing();
    ImGui::TextUnformatted(TR(h, "Режим стрельбы", "Fire mode"));
    {
        int mode = std::clamp(cfg.triggerFireMode, 0, 1);
        const char* labels[2] = {
            TR(h, "По перекрестию", "Crosshair target"),
            TR(h, "Шанс 100%", "100% hit chance")
        };
        if (ChipRow(h, "trig_fire_mode", &mode, labels, 2))
            cfg.triggerFireMode = mode;
    }

    SubHeader(TR(h, "Хитбокс триггера", "Trigger hitbox"));
    HitboxMaskChecks("trig_hb", &cfg.triggerHitboxMask, h.ru);

    SubHeader(TR(h, "Профиль оружия", "Weapon profile"));
    h.WeaponSelector("studio_trig_weapon", &cfg.weaponSelected, 0.f);
    {
        const int pid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        auto& tw = cfg.triggerWeapons[pid];
        ImGui::TextDisabled("%s", WeaponProfiles::Name(pid, h.ru));
        h.Toggle(TR(h, "Включить триггер для этого оружия", "Enable trigger for this weapon"), &tw.enabled);
        h.Toggle(TR(h, "Использовать хитбокс аима", "Use aim hitbox"), &tw.useAim);
        h.Toggle(TR(h, "Липкий режим", "Sticky"), &tw.sticky);
        h.SliderF(TR(h, "Задержка перед", "Delay before"),
                  &tw.delayBeforeMs, 0.f, 200.f, "%.0fms");
        h.SliderF(TR(h, "Задержка после", "Delay after"),
                  &tw.delayAfterMs, 0.f, 300.f, "%.0fms");
        h.SliderF(TR(h, "Сколько держать, мс", "Spray hold, ms"),
                  &tw.sprayHoldMs, 50.f, 2000.f, "%.0fms");

        const float halfW = (ImGui::GetContentRegionAvail().x - 6.f * std::max(0.75f, h.gs)) * 0.5f;
        if (ImGui::Button(TR(h, "Копировать", "Copy"), ImVec2(halfW, 0.f))) {
            cfg.triggerClipboard = tw;
            cfg.triggerClipboardValid = true;
        }
        ImGui::SameLine(0.f, 6.f);
        ImGui::BeginDisabled(!cfg.triggerClipboardValid);
        if (ImGui::Button(TR(h, "Вставить", "Paste"), ImVec2(halfW, 0.f)))
            tw = cfg.triggerClipboard;
        ImGui::EndDisabled();
    }

    SubHeader(TR(h, "ИИ-триггер", "AI trigger"));
    h.Toggle(TR(h, "Включить ИИ-триггер", "Enable AI trigger"), &cfg.aiTriggerEnabled);
    AiPolicyChips(h, "trig_ai_mode", &cfg.aiTriggerEnabled, &cfg.aiTriggerMode, &cfg.aiRecordSelf, h.ru);
    ImGui::BeginDisabled(!cfg.aiTriggerEnabled);
    h.SliderF(TR(h, "Порог вероятности", "Probability threshold"),
              &cfg.aiTriggerThreshold, 0.f, 1.f, "%.2f");
    ImGui::EndDisabled();
}

// ---------------------------------------------------------------------------
// Recoil control inspector
// ---------------------------------------------------------------------------

void InspectRcs(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Контроль отдачи", "Recoil control"));
    h.Toggle(TR(h, "Включить контроль отдачи", "Enable recoil control"), &cfg.rcsMaster);

    ImGui::Spacing();
    ImGui::TextUnformatted(TR(h, "Профиль оружия", "Weapon profile"));
    h.WeaponSelector("studio_rcs_weapon", &cfg.weaponSelected, 0.f);

    {
        const int pid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        auto& rc = cfg.rcsWeapons[pid];
        ImGui::TextDisabled("%s", WeaponProfiles::Name(pid, h.ru));
        h.Toggle(TR(h, "Включить отдачу для этого оружия", "Enable recoil for this weapon"), &rc.enabled);
        h.SliderF(TR(h, "Вертикаль", "Vertical"), &rc.strengthY, 0.f, 100.f, "%.0f%%");
        h.SliderF(TR(h, "Горизонталь", "Horizontal"), &rc.strengthX, 0.f, 100.f, "%.0f%%");
        h.SliderI(TR(h, "С какой пули", "Start bullet"), &rc.startBullet, 1, 30);
        h.SliderF(TR(h, "Амплитуда, °", "Amplitude, deg"), &rc.errorDeg, 0.f, 2.f, "%.2f°");
        h.SliderF(TR(h, "Частота, Гц", "Frequency, Hz"), &rc.errorHz, 0.1f, 10.f, "%.1f Hz");
        h.SliderF(TR(h, "Случайный джиттер, °", "Random jitter, deg"),
                  &rc.errorJitter, 0.f, 0.5f, "%.3f°");
    }

    SubHeader(TR(h, "NN отдача", "NN recoil"));
    h.Toggle(TR(h, "Включить NN", "Enable NN"), &cfg.nnRecoil);
    ImGui::BeginDisabled(!cfg.nnRecoil);
    h.SliderF(TR(h, "Смешивание NN (0 = анализ, 1 = NN)", "NN blend (0 = analytic, 1 = NN)"),
              &cfg.nnRecoilStrength, 0.f, 1.f, "%.2f");
    ImGui::EndDisabled();
    h.Toggle(TR(h, "Запись данных", "Record data"), &cfg.nnRecord);

    SubHeader(TR(h, "ИИ-отдача", "AI recoil"));
    h.Toggle(TR(h, "Включить ИИ-отдачу", "Enable AI recoil"), &cfg.aiRecoilEnabled);
    AiPolicyChips(h, "rcs_ai_mode", &cfg.aiRecoilEnabled, &cfg.aiRecoilMode, &cfg.aiRecordSelf, h.ru);
    ImGui::BeginDisabled(!cfg.aiRecoilEnabled);
    if (cfg.aiRecoilMode == 2)
        h.SliderF(TR(h, "Сила смешивания##rcsblend", "Blend strength##rcsblend"),
                  &cfg.aiRecoilBlend, 0.f, 1.f, "%.2f");
    ImGui::EndDisabled();
}

// ---------------------------------------------------------------------------
// Per-feature reset (only the fields owned by the feature)
// ---------------------------------------------------------------------------

void ResetAim(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.aimbotEnabled = d.aimbotEnabled;
    cfg.aimVariant = d.aimVariant;
    cfg.aimActivation = d.aimActivation;
    cfg.aimBind = d.aimBind;
    cfg.aimbotDrawFov = d.aimbotDrawFov;
    cfg.aimbotDrawTarget = d.aimbotDrawTarget;
    cfg.aimbotFlashCheck = d.aimbotFlashCheck;
    cfg.aimbotFov = d.aimbotFov;
    cfg.aimbotSmooth = d.aimbotSmooth;
    cfg.aimbotBone = d.aimbotBone;
    cfg.aimbotHitboxMask = d.aimbotHitboxMask;
    cfg.aimbotTargetSwitchDelay = d.aimbotTargetSwitchDelay;
    cfg.hitHeadRadius = d.hitHeadRadius;
    cfg.hitBodyRadius = d.hitBodyRadius;
    cfg.hitLegsRadius = d.hitLegsRadius;
    cfg.hitArmsRadius = d.hitArmsRadius;
    cfg.gateVisibility = d.gateVisibility;
    cfg.gateMemoryMs = d.gateMemoryMs;
    cfg.gateSmoke = d.gateSmoke;
    cfg.smokeRadius = d.smokeRadius;
    cfg.gateFailOpen = d.gateFailOpen;
    cfg.nnRanker = d.nnRanker;
    cfg.nnRankerThreshold = d.nnRankerThreshold;
    cfg.aiAimEnabled = d.aiAimEnabled;
    cfg.aiAimMode = d.aiAimMode;
    cfg.aiAimBlend = d.aiAimBlend;
    for (int i = 0; i < OverlayConfig::kWeaponCount; ++i)
        cfg.aimWeapons[i] = d.aimWeapons[i];
}

void ResetTrigger(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.triggerMaster = d.triggerMaster;
    cfg.triggerFireMode = d.triggerFireMode;
    cfg.triggerHitboxMask = d.triggerHitboxMask;
    cfg.triggerBind = d.triggerBind;
    cfg.triggerClipboard = d.triggerClipboard;
    cfg.triggerClipboardValid = d.triggerClipboardValid;
    cfg.aiTriggerEnabled = d.aiTriggerEnabled;
    cfg.aiTriggerThreshold = d.aiTriggerThreshold;
    for (int i = 0; i < OverlayConfig::kWeaponCount; ++i)
        cfg.triggerWeapons[i] = d.triggerWeapons[i];
}

void ResetRcs(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.rcsMaster = d.rcsMaster;
    cfg.nnRecoil = d.nnRecoil;
    cfg.nnRecoilStrength = d.nnRecoilStrength;
    cfg.nnRecord = d.nnRecord;
    cfg.aiRecoilEnabled = d.aiRecoilEnabled;
    cfg.aiRecoilMode = d.aiRecoilMode;
    cfg.aiRecoilBlend = d.aiRecoilBlend;
    for (int i = 0; i < OverlayConfig::kWeaponCount; ++i)
        cfg.rcsWeapons[i] = d.rcsWeapons[i];
}

} // namespace Studio
} // namespace Silenzio
