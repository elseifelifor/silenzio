#pragma once
// Silenzio - Gui/SearchIndex.h : smart RU/EN search index over every GUI section.
//
// Pure header: UTF-8 normalization (case, ё/е, whitespace), token matching with
// prefix/substring and a small typo tolerance (edit distance on codepoints).
// Each entry carries the tab/sub-tab to open and an anchor id the panels use
// to scroll to and pulse-highlight the matching section.

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace Silenzio {
namespace Search {

struct Entry {
    const char* id;
    const char* titleRU;
    const char* titleEN;
    const char* pathRU;
    const char* pathEN;
    int         tab;       // 0 Aimbot 1 Visual 2 Recoil 3 Misc 4 Configs 5 Skins 6 Settings
    int         subTab;    // visual sub-tab or -1
    const char* synonyms;  // extra RU/EN keywords
    const char* snippetRU;
    const char* snippetEN;
};

inline constexpr Entry kEntries[] = {
    // ---------------- Aimbot ----------------
    { "aim_enable", "Включить аимбот", "Enable aimbot", "Аимбот", "Aimbot", 0, -1,
      "aim aimbot аим аимбот включить enable", "Главный переключатель аимбота", "Main aimbot switch" },
    { "aim_activation", "Аим по кнопке / при атаке", "Aim on key / on attack", "Аимбот → Активация", "Aimbot → Activation", 0, -1,
      "aim activation key attack кнопка атака always всегда", "Режим активации: всегда, по кнопке, при атаке", "Activation mode: always, key, on attack" },
    { "aim_variant", "Вариация аима", "Aim variation", "Аимбот → Вариация", "Aimbot → Variation", 0, -1,
      "aim assist variant доводка помощь мягкий assist обычный classic", "Обычный аим или мягкая помощь в доводке", "Classic aim or gentle aim assist" },
    { "aim_smooth", "Плавность", "Smooth", "Аимбот → Плавность", "Aimbot → Smooth", 0, -1,
      "smooth плавность скорость", "Скорость наведения; в Trusted Mode замедляется", "Aim speed; slowed down in Trusted Mode" },
    { "aim_fov", "FOV", "FOV", "Аимбот → FOV", "Aimbot → FOV", 0, -1,
      "fov радиус поле зрения", "Радиус захвата цели в градусах", "Target capture radius in degrees" },
    { "aim_draw", "Показать FOV / цель", "Show FOV / target", "Аимбот → Индикация", "Aimbot → Indicators", 0, -1,
      "fov target цель показать overlay", "Круг FOV и маркер цели", "FOV circle and target marker" },
    { "aim_flash", "Проверка ослепления", "Flash check", "Аимбот → Проверки", "Aimbot → Checks", 0, -1,
      "flash ослепление флешка", "Не целиться, пока игрок ослеплён", "Skip targets while flashed" },
    { "aim_hitbox", "Хитбокс аима", "Aim hitbox", "Аимбот → Хитбокс", "Aimbot → Hitbox", 0, -1,
      "hitbox хитбокс голова тело ноги руки head body legs arms", "Выбор зон поражения и радиусов", "Hitbox zones and radii" },
    { "aim_radii", "Радиусы хитбоксов", "Hitbox radii", "Аимбот → Хитбокс → Радиусы", "Aimbot → Hitbox → Radii", 0, -1,
      "radii радиусы юниты units голова тело", "Радиусы головы, тела, ног и рук", "Head, body, legs and arms radii" },
    { "aim_switch", "Смена цели", "Target switch", "Аимбот → Смена цели", "Aimbot → Target switch", 0, -1,
      "target switch смена цели задержка delay", "Задержка перед сменой цели", "Delay before switching targets" },
    { "aim_gate", "Гейт видимости", "Visibility gate", "Аимбот → Гейт видимости", "Aimbot → Visibility gate", 0, -1,
      "gate visibility гейт видимость дым smoke память memory fail-open", "Жёсткий гейт, память spotted, дым", "Hard gate, spotted memory, smoke" },
    { "aim_nn", "NN ранжирование", "NN ranker", "Аимбот → NN ранжирование", "Aimbot → NN ranker", 0, -1,
      "nn ranker ранжирование нейросеть confidence", "Нейросетевой выбор цели", "Neural target ranking" },
    { "aim_weapon", "Профиль оружия", "Weapon profile", "Аимбот → Оружие", "Aimbot → Weapon", 0, -1,
      "weapon оружие профиль profile выбор", "Выбор профиля для редактирования", "Editing profile selector" },
    { "aim_ai", "ИИ-аим", "AI aim", "Аимбот → ИИ-аим", "Aimbot → AI aim", 0, -1,
      "ai nn нейро нейросеть аим модель стиль смешивание blend", "Нейро-наведение с ограничениями и fallback", "Neural aim with limits and analytic fallback" },

    // ---------------- Triggerbot ----------------
    { "trig_master", "Триггербот", "Triggerbot", "Аимбот → Триггербот", "Aimbot → Triggerbot", 0, -1,
      "trigger triggerbot триггер триггербот включить enable", "Глобальный переключатель триггера", "Global triggerbot switch" },
    { "trig_bind", "Клавиша триггера", "Trigger key", "Аимбот → Триггербот → Клавиша", "Aimbot → Triggerbot → Key", 0, -1,
      "trigger bind клавиша бинд key", "Кнопка активации триггера", "Trigger activation key" },
    { "trig_useaim", "Использовать хитбокс аима", "Use aim hitbox", "Аимбот → Триггербот → Хитбокс", "Aimbot → Triggerbot → Hitbox", 0, -1,
      "use aim hitbox хитбокс аима", "Триггер стреляет по зонам аима", "Trigger uses aimbot zones" },
    { "trig_sticky", "Липкий режим", "Sticky", "Аимбот → Триггербот → Липкий", "Aimbot → Triggerbot → Sticky", 0, -1,
      "sticky липкий липкий режим trigger триггер", "Держит цель после первой пули", "Keeps the target after the first bullet" },
    { "trig_hitbox", "Хитбокс триггера", "Trigger hitbox", "Аимбот → Триггербот → Хитбокс", "Aimbot → Triggerbot → Hitbox", 0, -1,
      "trigger hitbox хитбокс триггера голова тело ноги руки", "Зоны поражения триггера", "Trigger hit zones" },
    { "trig_delay", "Задержка триггера", "Trigger delay", "Аимбот → Триггербот → Задержки", "Aimbot → Triggerbot → Delays", 0, -1,
      "delay задержка перед после before after ms", "Задержка до и после выстрела", "Delay before and after the shot" },
    { "trig_copy", "Копировать / вставить профиль", "Copy / paste profile", "Аимбот → Триггербот → Профиль", "Aimbot → Triggerbot → Profile", 0, -1,
      "copy paste копировать вставить профиль", "Перенос настроек между профилями", "Copy settings between weapon profiles" },
    { "trig_weapon", "Профиль оружия (триггер)", "Weapon profile (trigger)", "Аимбот → Триггербот → Оружие", "Aimbot → Triggerbot → Weapon", 0, -1,
      "trigger weapon профиль оружие триггер", "Выбор профиля для редактирования", "Profile being edited" },
    { "trig_ai", "ИИ-триггер", "AI trigger", "Аимбот → Триггербот → ИИ-триггер", "Aimbot → Triggerbot → AI trigger", 0, -1,
      "ai nn нейро триггер trigger порог threshold вероятность", "Нейро-триггер под safety-гейтами", "Neural trigger under safety gates" },

    // ---------------- Visual: Enemies ----------------
    { "esp_enable", "Включить ESP", "Enable ESP", "Визуал → Противники", "Visual → Enemies", 1, 0,
      "esp enemies противники включить enable", "Главный переключатель ESP", "Main ESP switch" },
    { "esp_visible", "Только видимые (ESP)", "Only visible (ESP)", "Визуал → Противники → Видимость", "Visual → Enemies → Visibility", 1, 0,
      "esp visible видимые стены", "Только видимые противники; принудительно в Trusted Mode", "Visible enemies only; forced in Trusted Mode" },
    { "esp_box", "Рамка", "Box", "Визуал → Противники → Игрок", "Visual → Enemies → Player", 1, 0,
      "box рамка коробка", "Рамка вокруг противника", "Box around enemies" },
    { "esp_skeleton", "Скелет", "Skeleton", "Визуал → Противники → Игрок", "Visual → Enemies → Player", 1, 0,
      "skeleton скелет кости", "Скелет противника", "Player skeleton" },
    { "esp_head", "Голова", "Head", "Визуал → Противники → Игрок", "Visual → Enemies → Player", 1, 0,
      "head голова точка", "Маркер головы", "Head marker" },
    { "esp_health", "Здоровье", "Health", "Визуал → Противники → Инфо", "Visual → Enemies → Info", 1, 0,
      "health здоровье hp", "Полоса здоровья", "Health bar" },
    { "esp_name", "Имя", "Name", "Визуал → Противники → Инфо", "Visual → Enemies → Info", 1, 0,
      "name имя ник nick", "Имя противника", "Player name" },
    { "esp_weapon", "Оружие", "Weapon", "Визуал → Противники → Инфо", "Visual → Enemies → Info", 1, 0,
      "weapon оружие", "Оружие в руках", "Held weapon" },
    { "esp_distance", "Дистанция", "Distance", "Визуал → Противники → Инфо", "Visual → Enemies → Info", 1, 0,
      "distance дистанция расстояние", "Расстояние до цели", "Distance to target" },
    { "esp_snapline", "Линии", "Snapline", "Визуал → Противники → Инфо", "Visual → Enemies → Info", 1, 0,
      "snapline линия линия к цели", "Линия от центра экрана", "Line from screen center" },
    { "esp_layout", "Раскладка ESP", "ESP layout", "Визуал → Противники → Превью", "Visual → Enemies → Preview", 1, 0,
      "layout раскладка перетаскивание маркер сброс", "Перетаскивание элементов на превью", "Drag elements on the preview" },
    { "sound_esp", "Sound ESP", "Sound ESP", "Визуал → Противники → Sound ESP", "Visual → Enemies → Sound ESP", 1, 0,
      "sound звук шаги кольцо ring", "Кольца шагов под ногами", "Footstep rings" },

    // ---------------- Visual: Chams ----------------
    { "chams_enable", "Чамсы", "Chams", "Визуал → Чамсы", "Visual → Chams", 1, 1,
      "chams чамсы подсветка", "Подсветка моделей", "Model highlighting" },
    { "chams_visible", "Видимые", "Visible", "Визуал → Чамсы → Видимые", "Visual → Chams → Visible", 1, 1,
      "visible видимые цвет стиль material", "Цвет и стиль видимых", "Visible color and style" },
    { "chams_walls", "Сквозь стены", "Through walls", "Визуал → Чамсы → Сквозь стены", "Visual → Chams → Through walls", 1, 1,
      "through walls сквозь стены occupied", "Цвет и стиль за препятствиями", "Occluded color and style" },
    { "mat_chams_enable", "Material Chams", "Material Chams", "Визуал → Чамсы → Material Chams", "Visual → Chams → Material Chams", 1, 1,
      "material chams материалы чамсы flat glow hologram metallic", "Материальные чамсы как в референсе", "Native material chams" },
    { "mat_chams_groups", "Группы Material Chams", "Material Chams groups", "Визуал → Чамсы → Material Chams → Группы", "Visual → Chams → Material Chams → Groups", 1, 1,
      "material chams enemies team bomb items local weapon группы враги союзники", "Свои материалы для каждой группы", "Per-group materials and layers" },

    // ---------------- Visual: Items (replaces the old Weapons tab) ----------------
    { "weapon_esp", "ESP предметов", "Item ESP", "Визуал → Предметы", "Visual → Items", 1, 2,
      "item items weapon esp оружие предметы", "Оружие и предметы на земле", "Dropped weapons and items" },
    { "weapon_dropped", "Предметы на земле", "Dropped items", "Визуал → Предметы → Предметы", "Visual → Items → Dropped", 1, 2,
      "dropped дропнутое оружие на земле c4 гранаты наборы патроны", "Оружие, гранаты, C4 и наборы на земле", "Weapons, grenades, C4 and kits on the ground" },
    { "weapon_display", "Отображение предметов", "Item display", "Визуал → Предметы → Отображение", "Visual → Items → Display", 1, 2,
      "display отображение названия патроны c4", "Что показывать у предметов", "Item ESP options" },

    // ---------------- Visual: World ----------------
    { "world_weather", "Погода", "Weather", "Визуал → Мир → Погода", "Visual → World → Weather", 1, 3,
      "weather погода дождь rain снег snow искры sparks", "Дождь, снег и искры", "Rain, snow and sparks" },
    { "world_crosshair", "Прицел", "Crosshair", "Визуал → Худ → Прицел", "Visual → HUD → Crosshair", 1, 4,
      "crosshair прицел кастом прицел цвет размер зазор толщина", "Кастомный прицел", "Custom crosshair" },
    { "world_hitmarker", "Хитмаркер", "Hitmarker", "Визуал → Худ → Бой", "Visual → HUD → Combat", 1, 4,
      "hitmarker хитмаркер попадание маркер", "Маркер попадания и урон текстом", "Hit confirmation marker" },
    { "world_killfx", "Эффекты", "Effects", "Визуал → Мир → Эффекты", "Visual → World → Effects", 1, 3,
      "kill effects эффекты ashes explosion singularity glitch frost meteor tornado supernova", "Эффекты убийства и аура вокруг себя", "Kill effects and self aura" },
    { "world_selfaura", "Аура вокруг себя", "Self aura", "Визуал → Мир → Эффекты", "Visual → World → Effects", 1, 3,
      "self aura аура вокруг себя эффект", "Аура вокруг локального игрока", "Self-aura overlay effect" },
    { "world_nades", "ESP гранат", "Grenade ESP", "Разное → Гранаты", "Misc → Grenades", 3, 1,
      "grenades гранаты esp траектории таймеры дым огонь", "Гранаты: траектории, таймеры, зоны", "Grenade trails, timers and areas" },
    { "world_items", "ESP предметов", "Item ESP", "Визуал → Предметы", "Visual → Items", 1, 2,
      "items предметы оружие c4 наборы сапёра патроны", "Предметы на земле", "Dropped weapons, utility and C4" },
    { "world_removals", "Удаление эффектов", "Removals", "Разное → Прочее → Удаление эффектов", "Misc → Other → Removals", 3, 2,
      "no smoke дым no scope прицел размытие", "Убрать дым и эффекты прицела", "Remove smoke and scope effects" },
    { "world_glow", "Обводка", "Outline glow", "Визуал → Чамсы → Обводка", "Visual → Chams → Outline glow", 1, 1,
      "glow обводка бомба предметы гранаты", "Подсветка бомбы, предметов и гранат", "Glow for bomb, items and grenades" },
    { "world_view", "Камера и обзор", "Camera & view", "Визуал → Мир → Камера и обзор", "Visual → World → Camera & view", 1, 3,
      "fov viewmodel камера обзор", "Свой FOV и viewmodel", "Custom FOV and viewmodel" },

    // ---------------- Visual: HUD ----------------
    { "hud_watermark", "Watermark", "Watermark", "Визуал → Худ → Watermark", "Visual → HUD → Watermark", 1, 4,
      "watermark ватермарка ник nick фпс fps часы", "Плашка с ником, FPS и временем", "Nick, FPS and clock card" },
    { "hud_binds", "Bind HUD", "Bind HUD", "Визуал → Худ → Bind HUD", "Visual → HUD → Bind HUD", 1, 4,
      "bind hud бинды клавиши список биндов", "Активные бинды и режимы", "Active binds and modes" },
    { "hud_bomb", "Таймер бомбы", "Bomb timer", "Визуал → Худ → Таймер бомбы", "Visual → HUD → Bomb timer", 1, 4,
      "bomb таймер бомбы c4 defuse разминирование", "Таймер заложенной бомбы", "Planted C4 timer" },
    { "hud_spectators", "Список наблюдателей", "Spectator list", "Визуал → Худ → Наблюдатели", "Visual → HUD → Spectators", 1, 4,
      "spectators наблюдатели спектаторы список наблюдателей", "Кто смотрит за вами", "Who is watching you" },
    { "hud_glass", "Liquid Glass", "Liquid Glass", "Визуал → Худ → Стиль", "Visual → HUD → Style", 1, 4,
      "liquid glass стекло стиль карточки hud", "Стеклянный стиль HUD-карточек", "Glass style for HUD cards" },
    { "hud_layout", "Раскладка HUD", "HUD layout", "Визуал → Худ → Раскладка", "Visual → HUD → Layout", 1, 4,
      "layout раскладка hud перетаскивание drag сброс reset", "Перетаскивание карточек при открытом меню", "Drag cards while the menu is open" },
    { "hud_velocity", "График скорости", "Velocity graph", "Визуал → Худ → Виджеты оверлея", "Visual → HUD → Overlay widgets", 1, 4,
      "velocity graph скорость график виджет", "График скорости игрока", "Player velocity graph widget" },
    { "hud_radar_overlay", "Радар-оверлей", "Radar overlay", "Визуал → Худ → Виджеты оверлея", "Visual → HUD → Overlay widgets", 1, 4,
      "radar overlay радар оверлей виджет", "Отдельный радар поверх игры", "Draggable overlay radar widget" },

    // ---------------- Recoil ----------------
    { "rcs_master", "Контроль отдачи", "Recoil control", "Аимбот → Контроль отдачи", "Aimbot → Recoil control", 2, -1,
      "rcs recoil отдача контроль rcs", "Глобальный переключатель контроля отдачи", "Global recoil control switch" },
    { "rcs_weapon", "Оружие отдачи", "Recoil weapon", "Аимбот → Контроль отдачи → Оружие", "Aimbot → Recoil control → Weapon", 2, -1,
      "rcs weapon оружие профиль", "Профиль для редактирования", "Profile being edited" },
    { "rcs_strength", "Вертикаль / горизонталь", "Vertical / horizontal", "Аимбот → Контроль отдачи → Сила", "Aimbot → Recoil control → Strength", 2, -1,
      "strength сила вертикаль горизонталь vertical horizontal start bullet пуля", "Сила компенсации и стартовая пуля", "Compensation strength and start bullet" },
    { "rcs_error", "Погрешность", "Error", "Аимбот → Контроль отдачи → Погрешность", "Aimbot → Recoil control → Error", 2, -1,
      "error погрешность амплитуда частота джиттер", "Естественная погрешность контроля", "Deliberate imperfection" },
    { "rcs_nn", "NN отдача", "NN recoil", "Аимбот → Контроль отдачи → NN отдача", "Aimbot → Recoil control → NN recoil", 2, -1,
      "nn recoil нейросеть отдача blend смешивание запись", "Нейросетевой контроль и запись данных", "Neural recoil control and recording" },
    { "rcs_ai", "ИИ-отдача", "AI recoil", "Аимбот → Контроль отдачи → ИИ-отдача", "Aimbot → Recoil control → AI recoil", 2, -1,
      "ai nn нейро отдача recoil стиль style blend смешивание", "Нейро-компенсация отдачи со стилем", "Neural recoil compensation with style" },
    { "rcs_preview", "Превью паттерна", "Pattern preview", "Аимбот → Контроль отдачи → Превью", "Aimbot → Recoil control → Preview", 2, -1,
      "preview превью паттерн разброс spray", "Визуализация разброса и компенсации", "Spray and compensation preview" },

    // ---------------- Misc ----------------
    // Groups (section 11): 0 Movement, 1 Grenades, 2 Other.
    { "misc_bhop", "Банихоп", "Bunny hop", "Разное → Движение", "Misc → Movement", 3, 0,
      "bhop bunny hop банихоп прыжок", "Автопрыжок", "Auto jump" },
    { "misc_strafe", "Автострейф", "Auto-strafe", "Разное → Движение", "Misc → Movement", 3, 0,
      "strafe автострейф стрейф air", "Автоматический стрейф в воздухе", "Automatic air strafing" },
    { "misc_autostop", "Автостоп", "Auto-stop", "Разное → Движение", "Misc → Movement", 3, 0,
      "autostop автостоп стоп quick stop wasd", "Быстрый стоп контр-стрейфом на земле", "Quick stop counter-strafe on the ground" },
    { "misc_jumpbug", "Jump bug", "Jump bug", "Разное → Движение", "Misc → Movement", 3, 0,
      "jumpbug jump bug прыжок баг присед", "Присед в падении и прыжок при посадке (внешний ввод)", "Duck in the air and jump on landing (external input)" },
    { "misc_nullbinds", "Null binds", "Null binds", "Разное → Движение", "Misc → Movement", 3, 0,
      "null binds snap tap противоположные клавиши", "Последняя нажатая из A/D или W/S побеждает", "Newest of A/D or W/S wins" },
    { "misc_grenade", "ESP гранат", "Grenade ESP", "Разное → Гранаты", "Misc → Grenades", 3, 1,
      "grenade траектория траектории граната гранаты esp таймеры дым огонь", "ESP гранат: траектории, таймеры и зоны", "Grenade ESP: trails, timers and areas" },
    { "misc_noflash", "Без ослепления", "No flash", "Разное → Прочее", "Misc → Other", 3, 2,
      "flash ослепление флешка", "Убирает эффект ослепления", "Removes flash effect" },
    { "misc_radar", "Радар", "Radar", "Разное → Прочее", "Misc → Other", 3, 2,
      "radar радар", "Показывает противников на обычном игровом радаре", "Shows enemies on the normal in-game radar" },
    { "misc_obs", "OBS Bypass", "OBS Bypass", "Разное → Прочее", "Misc → Other", 3, 2,
      "obs bypass захват экрана capture", "Скрывает оверлей от OBS", "Hides overlay from OBS" },
    { "misc_knife", "Кнайфбот", "Knife bot", "Разное → Прочее → Общее", "Misc → Other → General", 3, 2,
      "knife нож кнайфбот ближний бой укол удар melee", "Сам бьёт противника в досягаемости ножа: укол, если он убивает, иначе удар", "Melee attacks a nearby enemy: stab if lethal, otherwise slash" },
    { "misc_zeus", "Зевсбот", "Zeus bot", "Разное → Прочее → Общее", "Misc → Other → General", 3, 2,
      "zeus зевс тазер taser ближний бой", "Стреляет из тазера в противника в зоне досягаемости и в поле зрения", "Fires the taser at a visible enemy in range" },
    { "misc_autoaccept", "Автопринятие", "Auto accept", "Разное → Прочее → Общее", "Misc → Other → General", 3, 2,
      "accept автопринятие поиск матча matchmaking queue", "Автоматически принимает найденный матч", "Automatically accepts a found match" },
    { "misc_cancel", "Кнопка отмены", "Cancel button", "Разное → Прочее → Общее", "Misc → Other → General", 3, 2,
      "cancel отмена поиск матча matchmaking queue", "Отменяет поиск, пока матч ещё не запустился", "Cancels matchmaking before the match starts" },

    // ---------------- Configs ----------------
    { "cfg_library", "Библиотека конфигов", "Config library", "Конфиги → Библиотека", "Configs → Library", 4, -1,
      "configs конфиги библиотека список поиск", "Локальные конфиги в %LOCALAPPDATA%\\Silenzio", "Local configs in %LOCALAPPDATA%\\Silenzio" },
    { "cfg_import", "Импорт по коду", "Import by code", "Конфиги → Импорт", "Configs → Import", 4, -1,
      "import импорт код code slz1 8 символов вставить", "Вставка 8-символьного кода", "Paste an 8-character code" },
    { "cfg_actions", "Применить / сохранить", "Apply / save", "Конфиги → Действия", "Configs → Actions", 4, -1,
      "apply save применить сохранить duplicate дублировать rename переименовать delete удалить reset сброс", "Кнопки управления конфигом", "Config action buttons" },
    { "cfg_code", "Код конфига", "Config code", "Конфиги → Код", "Configs → Code", 4, -1,
      "code код поделиться copy копировать 8 символов", "8-символьный код конфига", "8-character config code" },

    // ---------------- Skins ----------------
    { "skins_enable", "Включить скины", "Enable skins", "Скины", "Skins", 5, -1,
      "skins скины paint kit краска покраска оружие включить enable", "Выбор paint kit для оружия", "Paint kit selection per weapon" },
    { "skins_preview", "Превью модели", "Model preview", "Скины → Превью", "Skins → Preview", 5, -1,
      "preview превью модель команда ct t поворот зум", "3D-превью персонажа и оружия", "3D character and weapon preview" },
    { "skins_weapons", "Оружие скинов", "Skin weapons", "Скины → Оружие", "Skins → Weapons", 5, -1,
      "weapons оружие каталог список поиск", "Список оружия с доступными paint kit", "Weapon list with available paint kits" },
    { "skins_skinlist", "Список скинов", "Skin list", "Скины → Скины", "Skins → Skins", 5, -1,
      "skins скины список редкость коллекция коллекции поиск default по умолчанию", "Выбор скина для выбранного оружия", "Skin selection for the chosen weapon" },
    { "skins_apply", "Применение скинов", "Skin application", "Скины → Применение", "Skins → Application", 5, -1,
      "apply применение offsets оффсеты статус unavailable недоступно", "Статус применения paint kit", "Paint kit application status" },
    { "skins_agents", "Скины персонажа", "Agent skins", "Скины → Персонаж", "Skins → Agents", 5, -1,
      "agent агент персонаж скин модель ct t", "Выбор скина персонажа для CT или T", "Choose character skin for CT or T" },
    { "skins_knife", "Скины ножей", "Knife skins", "Скины → Нож", "Skins → Knife", 5, -1,
      "knife нож ножи скины", "Все скины для ножей с 3D-превью", "All knife skins with 3D preview" },
    { "skins_gloves", "Скины перчаток", "Glove skins", "Скины → Перчатки", "Skins → Gloves", 5, -1,
      "gloves перчатки скины", "Все скины для перчаток с 3D-превью", "All glove skins with 3D preview" },
    { "skins_zeus", "Скины Зевса", "Zeus skins", "Скины → Зевс", "Skins → Zeus", 5, -1,
      "zeus зевс тазер скины", "Все скины для Зевса с 3D-превью", "All Zeus skins with 3D preview" },

    // ---------------- Settings ----------------
    { "set_theme", "Тема", "Theme", "Настройки → Внешний вид", "Settings → Appearance", 6, -1,
      "theme тема тёмная светлая dark light", "Тёмная или светлая тема", "Dark or light theme" },
    { "set_glass", "Стиль интерфейса", "Interface style", "Настройки → Внешний вид → Стиль", "Settings → Appearance → Style", 6, -1,
      "liquid glass glass стекло стиль classic классический blur размытие", "Classic или Liquid Glass для меню", "Classic or Liquid Glass menu style" },
    { "set_palette", "Палитра", "Color preset", "Настройки → Внешний вид", "Settings → Appearance", 6, -1,
      "palette палитра цвет accent акцент blood neon ice", "Пресеты акцентного цвета", "Accent color presets" },
    { "set_lang", "Язык", "Language", "Настройки → Интерфейс", "Settings → Interface", 6, -1,
      "language язык русский english", "Язык интерфейса", "Interface language" },
    { "set_scale", "Размер GUI", "GUI scale", "Настройки → Интерфейс", "Settings → Interface", 6, -1,
      "scale размер gui масштаб", "Масштаб интерфейса", "Interface scale" },
    { "set_bind", "Клавиша меню", "Menu key", "Настройки → Меню", "Settings → Menu", 6, -1,
      "menu bind клавиша меню key del", "Клавиша открытия меню", "Menu toggle key" },
    { "set_trusted", "Trusted Mode", "Trusted Mode", "Настройки → Trusted Mode", "Settings → Trusted Mode", 6, -1,
      "trusted mode трастед доверенный безопасный режим", "Ограничения эффективных значений", "Effective value restrictions" },
    { "set_ai", "ИИ-обучение", "AI training", "Настройки → ИИ-обучение", "Settings → AI training", 6, -1,
      "ai обучение тренировка нейросеть видео ссылки поток стиль модель кандидат shadow self training", "Обучение на про-видео, стили, кандидаты и метрики", "Pro video training, styles, candidates and metrics" },
    { "set_ai_video", "Видео и стили", "Video links and styles", "Настройки → ИИ-обучение → Видео", "Settings → AI training → Video", 6, -1,
      "video видео ссылка плейлист канал стиль профиль queue очередь", "Список публичных ссылок и меток стиля", "Public link list with style labels" },
    { "set_ai_train", "Запуск обучения", "Training run", "Настройки → ИИ-обучение → Обучение", "Settings → AI training → Training", 6, -1,
      "train обучение прогресс метрики логи кандидат модель", "Управление обучением и метриками", "Training controls and metrics" },
    { "set_ai_self", "Свой опыт и shadow", "Own experience and shadow", "Настройки → ИИ-обучение → Самообучение", "Settings → AI training → Self-training", 6, -1,
      "self record запись опыт shadow тень кандидат авто", "Запись компактных признаков и shadow-режим", "Compact feature recording and shadow mode" },
    { "set_ai_models", "Модели и кандидаты", "Models and candidates", "Настройки → ИИ-обучение → Модели", "Settings → AI training → Models", 6, -1,
      "model модель кандидат apply применить откат rollback удалить delete registry", "Реестр моделей, применение и откат", "Model registry, apply and rollback" },
    { "set_ai_resources", "Ресурсы обучения", "Training resources", "Настройки → ИИ-обучение → Ресурсы", "Settings → AI training → Resources", 6, -1,
      "cpu gpu threads потоки память ram буфер качество", "CPU/GPU, потоки и буфер потока", "CPU/GPU, threads and stream buffer" },
    { "esp_health_style", "Стиль здоровья", "Health style", "Визуал → Противники → Инфо → Здоровье", "Visual → Enemies → Info → Health", 1, 0,
      "health здоровье плашка bar текст сторона", "Сторона и стиль полосы здоровья", "Health bar side and plaque style" },
    { "sound_esp_style", "Стиль Sound ESP", "Sound ESP style", "Визуал → Противники → Sound ESP", "Visual → Enemies → Sound ESP", 1, 0,
      "sound esp стиль кольцо ripple волны цвет", "Стиль, цвет и параметры колец шагов", "Footstep ring style, color and shape" },
};

inline constexpr int kEntryCount = static_cast<int>(sizeof(kEntries) / sizeof(kEntries[0]));

struct Result {
    int entry = -1;
    int score = 0;
};

namespace detail {

inline void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline std::vector<uint32_t> DecodeUtf8(const std::string& s) {
    std::vector<uint32_t> out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        int extra = 0;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { ++i; continue; }
        if (i + static_cast<std::size_t>(extra) >= s.size()) { ++i; continue; }
        bool ok = true;
        for (int j = 1; j <= extra; ++j) {
            const unsigned char cc = static_cast<unsigned char>(s[i + static_cast<std::size_t>(j)]);
            if ((cc & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok) { ++i; continue; }
        out.push_back(cp);
        i += static_cast<std::size_t>(extra) + 1;
    }
    return out;
}

inline std::vector<uint32_t> NormalizeCodepoints(const std::string& s) {
    const std::vector<uint32_t> in = DecodeUtf8(s);
    std::vector<uint32_t> out;
    out.reserve(in.size());
    bool pendingSpace = false;
    for (uint32_t cp : in) {
        // Case fold ASCII + Cyrillic, fold ё/Ё -> е.
        if (cp >= 'A' && cp <= 'Z') cp = cp - 'A' + 'a';
        else if (cp >= 0x410 && cp <= 0x42F) cp += 0x20;         // А-Я -> а-я
        else if (cp == 0x401) cp = 0x435;                         // Ё -> е
        else if (cp == 0x451) cp = 0x435;                         // ё -> е
        else if (cp >= 0xC0 && cp <= 0xDF) cp += 0x20;            // Latin-1 uppercase
        const bool isLetter = (cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9') ||
                              (cp >= 0x430 && cp <= 0x44F);
        if (isLetter) {
            if (pendingSpace && !out.empty()) out.push_back(' ');
            pendingSpace = false;
            out.push_back(cp);
        } else {
            pendingSpace = true;
        }
    }
    return out;
}

inline std::string FromCodepoints(const std::vector<uint32_t>& cps) {
    std::string out;
    out.reserve(cps.size() * 2);
    for (uint32_t cp : cps) AppendUtf8(out, cp);
    return out;
}

inline std::string Normalize(const std::string& s) {
    return FromCodepoints(NormalizeCodepoints(s));
}

inline int EditDistance(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int maxDist) {
    const int n = static_cast<int>(a.size());
    const int m = static_cast<int>(b.size());
    if (std::abs(n - m) > maxDist) return maxDist + 1;
    std::vector<int> prev(static_cast<std::size_t>(m + 1)), cur(static_cast<std::size_t>(m + 1));
    for (int j = 0; j <= m; ++j) prev[static_cast<std::size_t>(j)] = j;
    for (int i = 1; i <= n; ++i) {
        cur[0] = i;
        int rowMin = cur[0];
        for (int j = 1; j <= m; ++j) {
            const int cost = (a[static_cast<std::size_t>(i - 1)] == b[static_cast<std::size_t>(j - 1)]) ? 0 : 1;
            cur[static_cast<std::size_t>(j)] = std::min({
                prev[static_cast<std::size_t>(j)] + 1,
                cur[static_cast<std::size_t>(j - 1)] + 1,
                prev[static_cast<std::size_t>(j - 1)] + cost });
            rowMin = std::min(rowMin, cur[static_cast<std::size_t>(j)]);
        }
        if (rowMin > maxDist) return maxDist + 1;
        prev.swap(cur);
    }
    return prev[static_cast<std::size_t>(m)];
}

inline std::vector<std::vector<uint32_t>> SplitWords(const std::vector<uint32_t>& cps) {
    std::vector<std::vector<uint32_t>> words;
    std::vector<uint32_t> cur;
    for (uint32_t cp : cps) {
        if (cp == ' ') {
            if (!cur.empty()) { words.push_back(cur); cur.clear(); }
        } else {
            cur.push_back(cp);
        }
    }
    if (!cur.empty()) words.push_back(cur);
    return words;
}

inline int MatchToken(const std::vector<uint32_t>& token,
                      const std::vector<std::vector<uint32_t>>& words,
                      const std::vector<uint32_t>& hay) {
    int best = 0;
    for (const auto& w : words) {
        if (w == token) return 120;
        if (w.size() > token.size() && std::equal(token.begin(), token.end(), w.begin()))
            best = std::max(best, 90);
    }
    if (best == 0) {
        for (std::size_t i = 0; i + token.size() <= hay.size(); ++i) {
            if (std::equal(token.begin(), token.end(), hay.begin() + static_cast<std::ptrdiff_t>(i))) {
                best = 60;
                break;
            }
        }
    }
    if (best == 0) {
        const int n = static_cast<int>(token.size());
        const int allowed = (n >= 7) ? 2 : ((n >= 4) ? 1 : 0);
        if (allowed > 0) {
            for (const auto& w : words) {
                const int dist = EditDistance(token, w, allowed);
                if (dist <= allowed) {
                    best = std::max(best, 40 - dist * 10);
                    break;
                }
            }
        }
    }
    return best;
}

inline int ScoreEntry(const Entry& e, const std::string& queryNorm) {
    const std::vector<uint32_t> q = NormalizeCodepoints(queryNorm);
    if (q.empty()) return 0;
    const std::string title = std::string(e.titleRU) + " " + e.titleEN;
    const std::string path = std::string(e.pathRU) + " " + e.pathEN;
    const std::string snip = std::string(e.snippetRU) + " " + e.snippetEN;
    const std::string syn = e.synonyms ? e.synonyms : "";
    const std::vector<uint32_t> hay = NormalizeCodepoints(title + " " + path + " " + snip + " " + syn);
    const std::vector<std::vector<uint32_t>> words = SplitWords(hay);
    const std::vector<std::vector<uint32_t>> tokens = SplitWords(q);
    if (tokens.empty()) return 0;
    int total = 0;
    for (const auto& t : tokens) {
        const int s = MatchToken(t, words, hay);
        if (s <= 0) return 0;
        total += s;
    }
    // Bonus when the whole normalized query is a prefix of the title.
    const std::string titleNorm = Normalize(title);
    if (titleNorm.size() >= queryNorm.size() &&
        titleNorm.compare(0, queryNorm.size(), queryNorm) == 0) {
        total += 70;
    }
    // Small bonus for shorter titles so the most specific match wins ties.
    total += std::max(0, 20 - static_cast<int>(titleNorm.size() / 4));
    return total;
}

} // namespace detail

// Returns ranked results (highest score first). Entries with zero match are omitted.
inline std::vector<Result> Query(const char* rawQuery, int maxResults = 12) {
    std::vector<Result> out;
    if (!rawQuery) return out;
    const std::string q = detail::Normalize(rawQuery);
    if (q.empty()) return out;
    out.reserve(kEntryCount);
    for (int i = 0; i < kEntryCount; ++i) {
        const int s = detail::ScoreEntry(kEntries[i], q);
        if (s > 0) out.push_back(Result{ i, s });
    }
    std::stable_sort(out.begin(), out.end(), [](const Result& a, const Result& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.entry < b.entry;
    });
    if (maxResults > 0 && static_cast<int>(out.size()) > maxResults)
        out.resize(static_cast<std::size_t>(maxResults));
    return out;
}

inline const Entry* EntryById(const char* id) {
    if (!id) return nullptr;
    for (int i = 0; i < kEntryCount; ++i)
        if (std::string(kEntries[i].id) == id) return &kEntries[i];
    return nullptr;
}

} // namespace Search
} // namespace Silenzio
