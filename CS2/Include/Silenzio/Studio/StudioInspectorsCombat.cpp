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

void AiModeChips(const Host& h, const char* id, int* mode, bool ru) {
    if (!mode) return;
    int m = std::clamp(*mode, 0, 2);
    const char* labels[3] = {
        ru ? "Аналитика" : "Analytic",
        ru ? "Нейро" : "Neural",
        ru ? "Смешивание" : "Blend"
    };
    if (ChipRow(h, id, &m, labels, 3)) *mode = m;
}

} // namespace

// ---------------------------------------------------------------------------
// Aimbot inspector
// ---------------------------------------------------------------------------

void InspectAim(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Аимбот", "Aimbot"));
    h.Toggle(TR(h, "Включить", "Enable"), &cfg.aimbotEnabled, nullptr, &cfg.aimBind);
    HintText(TR(h, "Клавиша аима — на чипе справа (ПКМ по названию открывает меню бинда).",
                 "Aim key lives on the bind chip (right-click the label for the bind menu)."));

    {
        int variant = std::clamp(cfg.aimVariant, 0, 1);
        const char* labels[2] = {
            TR(h, "Как сейчас", "Classic"),
            TR(h, "Помощь в доводке", "Aim assist")
        };
        if (ChipRow(h, "aim_variant", &variant, labels, 2))
            cfg.aimVariant = variant;
        HintText(cfg.aimVariant == 1
            ? TR(h, "Мягко подтягивает прицел к видимой цели рядом с перекрестием; не магнитит и не доводит сам.",
                 "Gently nudges the crosshair towards a visible target near it; never snaps or magnetizes.")
            : TR(h, "Обычное наведение с текущей плавностью.",
                 "Classic aiming with the current smoothness."));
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
        if (cfg.aimActivation == AimActivation::OnKey) {
            char keyHint[128];
            std::snprintf(keyHint, sizeof(keyHint), "%s: %s",
                          TR(h, "Клавиша аима", "Aim key"), KeyName(cfg.aimBind.vk, h.ru));
            HintText(keyHint);
        } else if (cfg.aimActivation == AimActivation::OnAttack) {
            HintText(TR(h, "При атаке · случайно со 2–4 пули; порог перевыбирается на каждое нажатие ЛКМ.",
                         "On attack · random 2–4 bullets; the threshold is re-rolled on every LMB press."));
        } else {
            HintText(TR(h, "Режим: Всегда — аим работает всё время, пока включён.",
                         "Mode: Always — aim runs the whole time it is enabled."));
        }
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
    HintText(TR(h, "Базовые значения; в игре и в превью используется профиль выбранного оружия ниже.",
                 "Base defaults; the game and the preview use the selected weapon profile below."));

    SubHeader(TR(h, "Отображение", "Display"));
    h.Toggle(TR(h, "Показать FOV", "Show FOV"), &cfg.aimbotDrawFov, cfg.accentColor);
    h.Toggle(TR(h, "Показать цель", "Show target"), &cfg.aimbotDrawTarget, cfg.accentColor);
    h.Toggle(TR(h, "Проверка ослепления", "Flash check"), &cfg.aimbotFlashCheck);
    HintText(TR(h, "Аим всегда целится только по видимым противникам.",
                 "Aim always targets visible enemies only."));

    SubHeader(TR(h, "Радиусы хитбоксов (юниты)", "Hitbox radii (units)"));
    h.SliderF(TR(h, "Голова##aimhr", "Head##aimhr"), &cfg.hitHeadRadius, 1.f, 16.f, "%.1f");
    h.SliderF(TR(h, "Тело##aimbr", "Body##aimbr"), &cfg.hitBodyRadius, 2.f, 30.f, "%.1f");
    h.SliderF(TR(h, "Ноги##aimlr", "Legs##aimlr"), &cfg.hitLegsRadius, 1.f, 20.f, "%.1f");
    h.SliderF(TR(h, "Руки##aimar", "Arms##aimar"), &cfg.hitArmsRadius, 1.f, 16.f, "%.1f");
    HintText(TR(h, "Радиусы общие для всех профилей.",
                 "Radii are shared by all profiles."));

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
    HintText(TR(h, "Применяется по оружию в руках; выбор — только для редактирования.",
                 "Applied to the held weapon; selection is for editing only."));
    {
        const int pid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        auto& aw = cfg.aimWeapons[pid];
        ImGui::TextDisabled("%s", WeaponProfiles::Name(pid, h.ru));
        h.SliderF(TR(h, "Плавность профиля", "Profile smooth"), &aw.smooth, 1.f, 30.f, "%.2f");
        h.SliderF(TR(h, "FOV профиля, °", "Profile FOV, deg"), &aw.fov, 0.5f, 30.f, "%.2f");
        h.SliderF(TR(h, "Смена цели профиля, мс", "Profile target switch, ms"),
                  &aw.targetSwitchDelay, 0.f, 500.f, "%.0fms");
        ImGui::TextUnformatted(TR(h, "Хитбокс аима", "Aim hitbox"));
        HitboxMaskChecks("aim_prof_hb", &aw.hitboxMask, h.ru);
        HintText(TR(h, "Сквозь стены не целится — только по видимым.",
                     "Never aims through walls — visible targets only."));
    }

    SubHeader(TR(h, "ИИ-аим", "AI aim"));
    h.Toggle(TR(h, "Включить ИИ-аим", "Enable AI aim"), &cfg.aiAimEnabled);
    ImGui::BeginDisabled(!cfg.aiAimEnabled);
    AiModeChips(h, "aim_ai_mode", &cfg.aiAimMode, h.ru);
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
    HintText(TR(h, "Клавиша триггера — на чипе справа (ПКМ по названию открывает меню бинда).",
                 "Trigger key lives on the bind chip (right-click the label for the bind menu)."));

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
        HintText(cfg.triggerFireMode == 1
            ? TR(h, "Стрельба только когда шанс попадания по цели равен 100%.",
                 "Fires only when the hit chance on the target is 100%.")
            : TR(h, "Стрельба, когда перекрестие наведено на выбранный хитбокс.",
                 "Fires while the crosshair is on the selected hitbox."));
    }
    HintText(TR(h, "Триггербот всегда стреляет только по видимым противникам.",
                 "Triggerbot always fires at visible enemies only."));

    SubHeader(TR(h, "Хитбокс триггера", "Trigger hitbox"));
    HitboxMaskChecks("trig_hb", &cfg.triggerHitboxMask, h.ru);
    HintText(TR(h, "Используется, если в профиле выключен «хитбокс аима».",
                 "Used when the profile's \"aim hitbox\" option is off."));

    SubHeader(TR(h, "Профиль оружия", "Weapon profile"));
    h.WeaponSelector("studio_trig_weapon", &cfg.weaponSelected, 0.f);
    HintText(TR(h, "Применяется по оружию в руках; выбор — только для редактирования.",
                 "Applied to the held weapon; selection is for editing only."));
    {
        const int pid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        auto& tw = cfg.triggerWeapons[pid];
        ImGui::TextDisabled("%s", WeaponProfiles::Name(pid, h.ru));
        h.Toggle(TR(h, "Использовать хитбокс аима", "Use aim hitbox"), &tw.useAim);
        h.Toggle(TR(h, "Липкий режим", "Sticky"), &tw.sticky);
        h.SliderF(TR(h, "Задержка перед", "Delay before"),
                  &tw.delayBeforeMs, 0.f, 200.f, "%.0fms");
        h.SliderF(TR(h, "Задержка после", "Delay after"),
                  &tw.delayAfterMs, 0.f, 300.f, "%.0fms");
        h.SliderF(TR(h, "Сколько держать, мс", "Spray hold, ms"),
                  &tw.sprayHoldMs, 50.f, 2000.f, "%.0fms");
        HintText(TR(h, "Только для автоматического оружия; остальные стреляют импульсом.",
                     "Automatic weapons only; others fire a single pulse."));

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
        if (cfg.triggerClipboardValid)
            HintText(TR(h, "В буфере: профиль триггера (можно вставить в другое оружие).",
                         "Clipboard: trigger profile (paste into another weapon)."));
    }

    SubHeader(TR(h, "ИИ-триггер", "AI trigger"));
    h.Toggle(TR(h, "Включить ИИ-триггер", "Enable AI trigger"), &cfg.aiTriggerEnabled);
    ImGui::BeginDisabled(!cfg.aiTriggerEnabled);
    h.SliderF(TR(h, "Порог вероятности", "Probability threshold"),
              &cfg.aiTriggerThreshold, 0.f, 1.f, "%.2f");
    HintText(TR(h, "Не обходит задержки, удержание спрея, cooldown и проверки видимости/дыма/ослепления.",
                 "Never bypasses delays, spray hold, cooldown or visibility/smoke/flash checks."));
    ImGui::EndDisabled();
}

// ---------------------------------------------------------------------------
// Recoil control inspector
// ---------------------------------------------------------------------------

void InspectRcs(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Контроль отдачи", "Recoil control"));
    h.Toggle(TR(h, "Включить контроль отдачи", "Enable recoil control"), &cfg.rcsMaster);
    HintText(TR(h, "Профиль выбирается по оружию в руках автоматически.",
                 "The profile is picked from the held weapon automatically."));

    ImGui::Spacing();
    ImGui::TextUnformatted(TR(h, "Профиль оружия", "Weapon profile"));
    h.WeaponSelector("studio_rcs_weapon", &cfg.weaponSelected, 0.f);
    HintText(TR(h, "Выбор в списке только для редактирования настроек.",
                 "Selection here only chooses what to edit."));

    {
        const int pid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        auto& rc = cfg.rcsWeapons[pid];
        ImGui::TextDisabled("%s", WeaponProfiles::Name(pid, h.ru));
        h.SliderF(TR(h, "Вертикаль", "Vertical"), &rc.strengthY, 0.f, 100.f, "%.0f%%");
        h.SliderF(TR(h, "Горизонталь", "Horizontal"), &rc.strengthX, 0.f, 100.f, "%.0f%%");
        h.SliderI(TR(h, "С какой пули", "Start bullet"), &rc.startBullet, 1, 30);
        h.SliderF(TR(h, "Амплитуда, °", "Amplitude, deg"), &rc.errorDeg, 0.f, 2.f, "%.2f°");
        h.SliderF(TR(h, "Частота, Гц", "Frequency, Hz"), &rc.errorHz, 0.1f, 10.f, "%.1f Hz");
        h.SliderF(TR(h, "Случайный джиттер, °", "Random jitter, deg"),
                  &rc.errorJitter, 0.f, 0.5f, "%.3f°");
        HintText(TR(h, "Погрешность меняется каждый спрей. В превью 30 пуль; «С какой пули» задаёт, с какого выстрела начинается компенсация.",
                     "Error is re-seeded on every spray. Preview simulates 30 bullets; start bullet sets where compensation begins."));
    }

    SubHeader(TR(h, "NN отдача", "NN recoil"));
    h.Toggle(TR(h, "Включить NN", "Enable NN"), &cfg.nnRecoil);
    ImGui::BeginDisabled(!cfg.nnRecoil);
    h.SliderF(TR(h, "Смешивание NN (0 = анализ, 1 = NN)", "NN blend (0 = analytic, 1 = NN)"),
              &cfg.nnRecoilStrength, 0.f, 1.f, "%.2f");
    HintText(TR(h, "Веса обучены; при 0 поведение как у аналитики.",
                 "Weights trained; 0 reproduces analytic RCS."));
    ImGui::EndDisabled();
    h.Toggle(TR(h, "Запись данных", "Record data"), &cfg.nnRecord);

    SubHeader(TR(h, "ИИ-отдача", "AI recoil"));
    h.Toggle(TR(h, "Включить ИИ-отдачу", "Enable AI recoil"), &cfg.aiRecoilEnabled);
    ImGui::BeginDisabled(!cfg.aiRecoilEnabled);
    AiModeChips(h, "rcs_ai_mode", &cfg.aiRecoilMode, h.ru);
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
