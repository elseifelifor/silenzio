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
    int         tab;       // 0 Aimbot 1 Visual 2 Recoil 3 Misc 4 Configs 5 Settings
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
    { "aim_smooth", "Плавность", "Smooth", "Аимбот → Плавность", "Aimbot → Smooth", 0, -1,
      "smooth плавность скорость", "Скорость наведения; в Trusted Mode замедляется", "Aim speed; slowed down in Trusted Mode" },
    { "aim_fov", "FOV", "FOV", "Аимбот → FOV", "Aimbot → FOV", 0, -1,
      "fov радиус поле зрения", "Радиус захвата цели в градусах", "Target capture radius in degrees" },
    { "aim_draw", "Показать FOV / цель", "Show FOV / target", "Аимбот → Индикация", "Aimbot → Indicators", 0, -1,
      "fov target цель показать overlay", "Круг FOV и маркер цели", "FOV circle and target marker" },
    { "aim_flash", "Проверка ослепления", "Flash check", "Аимбот → Проверки", "Aimbot → Checks", 0, -1,
      "flash ослепление флешка", "Не целиться, пока игрок ослеплён", "Skip targets while flashed" },
    { "aim_visible", "Только видимые (аим)", "Only visible (aim)", "Аимбот → Проверки", "Aimbot → Checks", 0, -1,
      "visible видимые стены visibility", "Только видимые цели; принудительно в Trusted Mode", "Visible targets only; forced in Trusted Mode" },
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

    // ---------------- Triggerbot ----------------
    { "trig_master", "Триггербот", "Triggerbot", "Аимбот → Триггербот", "Aimbot → Triggerbot", 0, -1,
      "trigger triggerbot триггер триггербот включить enable", "Глобальный переключатель триггера", "Global triggerbot switch" },
    { "trig_bind", "Клавиша триггера", "Trigger key", "Аимбот → Триггербот → Клавиша", "Aimbot → Triggerbot → Key", 0, -1,
      "trigger bind клавиша бинд key", "Кнопка активации триггера", "Trigger activation key" },
    { "trig_useaim", "Использовать хитбокс аима", "Use aim hitbox", "Аимбот → Триггербот → Хитбокс", "Aimbot → Triggerbot → Hitbox", 0, -1,
      "use aim hitbox хитбокс аима", "Триггер стреляет по зонам аима", "Trigger uses aimbot zones" },
    { "trig_sticky", "Липкий режим", "Sticky", "Аимбот → Триггербот → Липкий", "Aimbot → Triggerbot → Sticky", 0, -1,
      "sticky липкий липкий режим trigger триггер", "Держит цель после первой пули", "Keeps the target after the first bullet" },
    { "trig_visible", "Только видимые (триггер)", "Only visible (trigger)", "Аимбот → Триггербот → Видимость", "Aimbot → Triggerbot → Visibility", 0, -1,
      "visible видимые visibility триггер", "Только видимые цели; принудительно в Trusted Mode", "Visible targets only; forced in Trusted Mode" },
    { "trig_hitbox", "Хитбокс триггера", "Trigger hitbox", "Аимбот → Триггербот → Хитбокс", "Aimbot → Triggerbot → Hitbox", 0, -1,
      "trigger hitbox хитбокс триггера голова тело ноги руки", "Зоны поражения триггера", "Trigger hit zones" },
    { "trig_delay", "Задержка триггера", "Trigger delay", "Аимбот → Триггербот → Задержки", "Aimbot → Triggerbot → Delays", 0, -1,
      "delay задержка перед после before after ms", "Задержка до и после выстрела", "Delay before and after the shot" },
    { "trig_copy", "Копировать / вставить профиль", "Copy / paste profile", "Аимбот → Триггербот → Профиль", "Aimbot → Triggerbot → Profile", 0, -1,
      "copy paste копировать вставить профиль", "Перенос настроек между профилями", "Copy settings between weapon profiles" },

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

    // ---------------- Visual: Weapons ----------------
    { "weapon_esp", "ESP оружия", "Weapon ESP", "Визуал → Оружие", "Visual → Weapons", 1, 2,
      "weapon esp оружие", "Оружие в руках противника", "Enemy held weapon" },
    { "weapon_dropped", "Дропнутое оружие", "Dropped weapons", "Визуал → Оружие → Дропнутое", "Visual → Weapons → Dropped", 1, 2,
      "dropped дропнутое оружие на земле", "Оружие, лежащее на земле", "Weapons lying on the ground" },
    { "weapon_display", "Отображение оружия", "Weapon display", "Визуал → Оружие → Отображение", "Visual → Weapons → Display", 1, 2,
      "display отображение рамка имя дистанция", "Рамка, имя и дистанция", "Box, name and distance" },

    // ---------------- Visual: World ----------------
    { "world_objects", "Траектории гранат", "Grenade trajectory", "Визуал → Мир → Объекты", "Visual → World → Objects", 1, 3,
      "grenade траектория граната объекты objects", "Траектория полёта гранаты", "Grenade flight path" },
    { "world_weather", "Погода", "Weather", "Визуал → Мир → Погода", "Visual → World → Weather", 1, 3,
      "weather погода дождь rain снег snow искры sparks kill animation убийство", "Дождь, снег, искры и анимация убийства", "Rain, snow, sparks and kill animation" },
    { "world_crosshair", "Прицел", "Crosshair", "Визуал → Мир → Прицел", "Visual → World → Crosshair", 1, 3,
      "crosshair прицел кастом прицел цвет размер зазор толщина", "Кастомный прицел и его превью", "Custom crosshair and live preview" },
    { "world_hitmarker", "Хитмаркер", "Hitmarker", "Визуал → Мир → Прицел", "Visual → World → Crosshair", 1, 3,
      "hitmarker хитмаркер попадание маркер", "Маркер попадания", "Hit confirmation marker" },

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

    // ---------------- Recoil ----------------
    { "rcs_master", "Контроль отдачи", "Recoil control", "Отдача", "Recoil", 2, -1,
      "rcs recoil отдача контроль rcs", "Глобальный переключатель контроля отдачи", "Global recoil control switch" },
    { "rcs_weapon", "Оружие отдачи", "Recoil weapon", "Отдача → Оружие", "Recoil → Weapon", 2, -1,
      "rcs weapon оружие профиль", "Профиль для редактирования", "Profile being edited" },
    { "rcs_strength", "Вертикаль / горизонталь", "Vertical / horizontal", "Отдача → Сила", "Recoil → Strength", 2, -1,
      "strength сила вертикаль горизонталь vertical horizontal start bullet пуля", "Сила компенсации и стартовая пуля", "Compensation strength and start bullet" },
    { "rcs_error", "Погрешность", "Error", "Отдача → Погрешность", "Recoil → Error", 2, -1,
      "error погрешность амплитуда частота джиттер", "Естественная погрешность контроля", "Deliberate imperfection" },
    { "rcs_nn", "NN отдача", "NN recoil", "Отдача → NN отдача", "Recoil → NN recoil", 2, -1,
      "nn recoil нейросеть отдача blend смешивание запись", "Нейросетевой контроль и запись данных", "Neural recoil control and recording" },
    { "rcs_preview", "Превью паттерна", "Pattern preview", "Отдача → Превью", "Recoil → Preview", 2, -1,
      "preview превью паттерн разброс spray", "Визуализация разброса и компенсации", "Spray and compensation preview" },

    // ---------------- Misc ----------------
    { "misc_bhop", "Банихоп", "Bunny hop", "Разное → Движение", "Misc → Movement", 3, -1,
      "bhop bunny hop банихоп прыжок", "Автопрыжок", "Auto jump" },
    { "misc_strafe", "Автострейф", "Auto-strafe", "Разное → Движение", "Misc → Movement", 3, -1,
      "strafe автострейф стрейф", "Автоматический стрейф", "Automatic strafing" },
    { "misc_autostop", "Автостоп", "Auto-stop", "Разное → Движение", "Misc → Movement", 3, -1,
      "autostop автостоп стоп wasd", "Гасит WASD при прицеливании", "Releases WASD while aiming" },
    { "misc_noflash", "Без ослепления", "No flash", "Разное → Помощь", "Misc → Assists", 3, -1,
      "flash ослепление флешка", "Убирает эффект ослепления", "Removes flash effect" },
    { "misc_radar", "Радар", "Radar", "Разное → Помощь", "Misc → Assists", 3, -1,
      "radar радар", "Радар", "Radar" },
    { "misc_obs", "OBS Bypass", "OBS Bypass", "Разное → Захват экрана", "Misc → Screen capture", 3, -1,
      "obs bypass захват экрана capture", "Скрывает оверлей от OBS", "Hides overlay from OBS" },

    // ---------------- Configs ----------------
    { "cfg_library", "Библиотека конфигов", "Config library", "Конфиги → Библиотека", "Configs → Library", 4, -1,
      "configs конфиги библиотека список поиск", "Локальные конфиги в %LOCALAPPDATA%\\Silenzio", "Local configs in %LOCALAPPDATA%\\Silenzio" },
    { "cfg_import", "Импорт по коду", "Import by code", "Конфиги → Импорт", "Configs → Import", 4, -1,
      "import импорт код code slz1 вставить", "Вставка кода SLZ1-...", "Paste an SLZ1-... code" },
    { "cfg_actions", "Применить / сохранить", "Apply / save", "Конфиги → Действия", "Configs → Actions", 4, -1,
      "apply save применить сохранить duplicate дублировать rename переименовать delete удалить reset сброс", "Кнопки управления конфигом", "Config action buttons" },
    { "cfg_code", "Код конфига", "Config code", "Конфиги → Код", "Configs → Code", 4, -1,
      "code код поделиться copy копировать", "Код для обмена настройками", "Shareable settings code" },

    // ---------------- Settings ----------------
    { "set_theme", "Тема", "Theme", "Настройки → Внешний вид", "Settings → Appearance", 5, -1,
      "theme тема тёмная светлая dark light", "Тёмная или светлая тема", "Dark or light theme" },
    { "set_palette", "Палитра", "Color preset", "Настройки → Внешний вид", "Settings → Appearance", 5, -1,
      "palette палитра цвет accent акцент blood neon ice", "Пресеты акцентного цвета", "Accent color presets" },
    { "set_lang", "Язык", "Language", "Настройки → Интерфейс", "Settings → Interface", 5, -1,
      "language язык русский english", "Язык интерфейса", "Interface language" },
    { "set_scale", "Размер GUI", "GUI scale", "Настройки → Интерфейс", "Settings → Interface", 5, -1,
      "scale размер gui масштаб", "Масштаб интерфейса", "Interface scale" },
    { "set_bind", "Клавиша меню", "Menu key", "Настройки → Меню", "Settings → Menu", 5, -1,
      "menu bind клавиша меню key del", "Клавиша открытия меню", "Menu toggle key" },
    { "set_trusted", "Trusted Mode", "Trusted Mode", "Настройки → Trusted Mode", "Settings → Trusted Mode", 5, -1,
      "trusted mode трастед доверенный безопасный режим", "Ограничения эффективных значений", "Effective value restrictions" },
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
