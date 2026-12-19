# NN для контроля отдачи + ранжирование целей (Silenzio / CS2 external)

## Цель

Два независимых ML-модуля на фичах из памяти, без внешних ML-рантаймов:

- **A. NN-коррекция отдачи** — предсказывает *следующий* инкремент punch-угла и компенсирует его на упреждение (сейчас `Aimbot.h` реагирует на уже случившийся punch и отстаёт на кадр).
- **B. NN-ранжирование целей** — приоритет кандидатов при равной близости к прицелу.

**Отдельно и в первую очередь:** жёсткий гейт видимости, который убирает префайр за стеной/дымом/флешкой. Это главная жалоба и она **не решается нейросетью** — сеть не должна даже видеть невидимых кандидатов.

## Принятые решения

| Вопрос | Решение |
|---|---|
| Роль NN | Два независимых модуля |
| Вход модуля B | Признаки из памяти (не пиксели/YOLO) |
| Обучение | Рекордер на C++ → JSONL; тренер **тоже на C++** (Python на машине нет); инференс — header-only MLP |
| Гейт видимости | spotted-сейчас **ИЛИ** spotted ≤ N мс назад; fail-open если mask не заполняется |
| Доп. запреты | Дым (геометрия сферы) + локальная флешка |

## Инварианты (нарушать нельзя)

1. Невидимая цель **никогда** не попадает в кандидаты — ни для аима, ни для обучения, ни как фича ранкера.
2. NN только **добавляет** поправку к аналитике; при выключенном флаге поведение бит-в-бит как сейчас.
3. Все build-dependent значения — только в `Config/BuildOffsets.h`. Непроверенные — `[MINE]`/`[DUMP]` + runtime-проверка на правдоподобие.
4. Модель не включается, пока офлайн-метрика не лучше аналитического бейзлайна.
5. Инференс без аллокаций и без блокировок в горячем пути.

## Ключевой факт, на котором держится модуль A

Punch-угол — это **игровой оффсет**, он не зависит от того, куда мы двинули мышь. Значит запись данных не искажается нашими собственными `SendInput`, а метка «следующий punch-дельта» доступна бесплатно и детерминированно (без разметки руками). Это единственная причина, по которой NN здесь вообще осмысленна.

## Риск, который надо признать

Отдача CS2 детерминирована по оружию (`m_nRecoilSeed`, `m_flRecoilAngle/Magnitude`). Пер-оружийная таблица punch-кривой может оказаться **точнее** MLP. Поэтому:

- аналитический бейзлайн «next delta = текущая punch-velocity × dt» — обязательная планка приёмки;
- если MLP его не бьёт на held-out — модуль A не включается, остаётся таблица (план это допускает, см. задачу 12).

---

## Задачи (по порядку)

### Фаза 0 — антипрефайр (делать первой, NN не нужен)

**1. `CS2/Include/Silenzio/Combat/VisibilityGate.h`** (новый, header-only)
- Состояние по `pawn`: `lastSeenMs` (обновляется, когда `Player::visible == true`).
- `Allowed(p, nowMs, cfg)` → `true`, если `p.visible` **или** `nowMs - lastSeenMs <= cfg.gateMemoryMs` (default 200).
- `FailOpen`-детектор: если `visible == false` у **всех** врагов, но хотя бы у одного `boxH > 40 px` и это длится > 5 с → `maskUnavailable = true`, гейт перестаёт резать, один раз пишет `Log` и выставляет флаг в UI.
- Чистая логика без чтения памяти → покрывается тестом.

**2. Дым — `Combat/SmokeOcclusion.h`** (новый)
- Перечислять не-игровые сущности `64..1024` тем же `GameState::EntityByIndex` (как в `ESP.cpp:471`).
- Класс определять **переиспользуя существующий** путь `CEntityInstance → identity → designer name` (`ESP.cpp:495-511`), матч по `"smokegrenade_projectile"`. Не изобретать vtable-проверку.
- Активность: `m_bDidSmokeEffect = 0x1364`, центр: `m_vSmokeDetonationPos = 0x1378` (оба из `repos/client_dll.hpp:3695-3698`).
- Радиус ~144 юнита → **`[MINE]`**, вынести в конфиг `smokeRadius`.
- `Occluded(eye, targetBone)`: 3D point-to-segment против сферы. Добавить `DistPointSeg3D` в `AimMath.h` (чистая функция) + тест.
- Оффсеты дыма добавить в `BuildOffsets.h` с меткой `[DUMP]`, не проверено живьём.

**3. Флешка** — уже есть `GameState::ReadLocalFlashed` (`GameState.h:132`, `m_flFlashDuration = 0x1510`). Просто включить в гейт.

**4. Врезать гейт в аим и триггер**
- `Aimbot.h:154-155`: заменить `cfg.aimbotOnlyVisible && !p.visible` на `!VisibilityGate::Allowed(...) || SmokeOcclusion::Occluded(...)`.
- `Aimbot.h:134`: `localFlashed` → hard return (сейчас возвращается, оставить).
- `Triggerbot.h:65` и `CrosshairOnTarget`: тот же гейт.
- **Убрать** префайр-путь: цель за стеной не должна доходить до `PickBoneForMode`.

**5. Конфиг + UI** (`Gui.h`, `Gui.cpp` Save/Load, `Aimbot.h`)
- Новые ключи: `gateVisibility` (default on), `gateMemoryMs` (200), `gateSmoke` (on), `smokeRadius` (144), `gateFailOpen` (on).
- Добавить в `SaveConfig`/`LoadConfig` (`Gui.cpp:392` / `527`) — иначе не сохранятся.
- Секция в `DrawTabAimbot`: тумблеры + слайдер памяти гейта + индикатор `maskUnavailable`.

**6. Тест `CS2/Tests/visibility_test.cpp`**
- Гейт: spotted-сейчас, недавний, просроченный, fail-open.
- `DistPointSeg3D`: центр сферы на отрезке / вне / касание.
- Подключить в `CMakeLists.txt` под `SILENZIO_BUILD_TESTS`.

### Фаза 1 — инфраструктура NN

**7. `CS2/Include/Silenzio/Nn/Nn.h`** (новый, header-only)
- MLP фиксированной формы (`in → h1 → h2 → out`), `relu`/`tanh`, массивы на стеке, без `new`.
- `Forward(const float* in, float* out)` — без аллокаций.
- Веса — `constexpr float` из генерируемого заголовка.

**8. `CS2/Include/Silenzio/Nn/NnWeights.h`** (генерируется тренером, коммитится)
- Заглушка с нулями до первого обучения, чтобы сборка не падала.

**9. Тест `CS2/Tests/nn_test.cpp`**
- Forward вручную посчитанного MLP (2-3 нейрона) → сверка.
- Проверка, что `NnWeights.h` компилируется и размеры совпадают.

### Фаза 2 — модуль A (отдача)

**10. `CS2/Include/Silenzio/Nn/Recorder.h`**
- Пишет JSONL в `nn_data/` рядом с exe (путь через существующий `BuildExeRelative`-подход из `Gui.cpp`).
- Флаг `nnRecord` в конфиге, default off; ротация файла по сессии.
- Строка на кадр при `shots > 0`.

**11. `CS2/Include/Silenzio/Nn/RecoilModel.h`**
- Извлечение фич **только из проверенных значений**:
  `shots` (0x1EE8 ✓), `punchX/Y` (0x50 ✓), `dt`, `sens`, `fovAdjust` (0x149C ✓), `weapon defindex` (существующий `ReadActiveWeaponDefIndex`), `lastMouseCounts` (наш вывод).
  `punchVelX/Y` (`0x5C`, `[DUMP]`) — только если `finite && |v| < 2000`, иначе 0 + флаг «фича недоступна».
- Метка: `punch[t+1] - punch[t]`.
- `PredictDelta()` → поправка в градусах; суммируется с аналитикой в `Aimbot.h` рядом с `RecoilDelta` (`Aimbot.h:241-244`).

**12. `CS2/Tools/nn_train.cpp`** (отдельный exe, без Windows API)
- Читает JSONL, групповой split **по спреям** (не по кадрам — иначе утечка).
- Обучает MLP обычным backprop, фиксированный seed.
- Печатает MAE трёх моделей: `zero`, `velocity×dt` (бейзлайн), `MLP`.
- Экспортирует `NnWeights.h` **только если** MLP лучше бейзлайна, иначе exit code != 0.
- Опционально: генерация пер-оружийной таблицы punch-кривой, если MLP проиграл.

**13. Подключение**
- `Aimbot.h`: `nnRecoil` флаг (default off), поправка добавляется к `degX/degY`.
- При выключенном — путь не меняется.
- UI: тумблер «NN отдача», слайдер силы, кнопка «запись данных», счётчик сэмплов.

### Фаза 3 — модуль B (ранжирование)

**14. `CS2/Include/Silenzio/Nn/TargetRanker.h`**
- Фичи на кандидата: норм. расстояние до прицела, `w` (глубина), HP, дистанция, `spottedAgeMs`, доступность костей, скорость цели, число кандидатов.
- Выход — score; используется **только** для разрешения близких дистанций и гистерезиса переключения, **не** для обхода гейта.
- Кандидаты уже отфильтрованы Фазой 0 → невидимых в фичах нет.

**15. Разметка для B**
- Метка: по цели прошёл урон в течение 250 мс после нашего выстрела (сигнал уже есть: `UpdateHitDetection`, `main.cpp:228-234`).
- Групповой split по раундам.

**16. Включение**
- `nnRanker` флаг (default off), порог уверенности, fallback на «ближайший к прицелу».

### Фаза 4 — сборка

**17. `CMakeLists.txt`**
- `add_executable(nn_train ...)` + `add_custom_target` для запуска тренера вручную.
- Тесты `visibility_test`, `nn_test` под `SILENZIO_BUILD_TESTS`.
- `nn_data/` в `.gitignore`, `NnWeights.h` — коммитится.

---

## Затрагиваемые файлы

- Новые: `Combat/VisibilityGate.h`, `Combat/SmokeOcclusion.h`, `Nn/Nn.h`, `Nn/NnWeights.h`, `Nn/Recorder.h`, `Nn/RecoilModel.h`, `Nn/TargetRanker.h`, `CS2/Tools/nn_train.cpp`, `CS2/Tests/visibility_test.cpp`, `CS2/Tests/nn_test.cpp`.
- Изменяемые: `Aimbot.h`, `Triggerbot.h`, `AimMath.h` (3D-сегмент), `Config/BuildOffsets.h` (дым), `Gui/Gui.h`, `Gui/Gui.cpp` (Save/Load + панели), `CS2/Source/main.cpp` (вызовы гейта/рекордера), `CMakeLists.txt`, `.gitignore`.

## Валидация

1. `cmake --build build --target Silenzio` — 0 warnings (`-Wall -Wextra`).
2. `ctest` — `aimmath_test`, `grenade_json_test`, `visibility_test`, `nn_test` все Passed.
3. Живой прогон Фазы 0: враг за стеной не подсвечивается как цель; враг в дыму не берётся; при флешке аим молчит; в матче без mask срабатывает fail-open + предупреждение в UI.
4. Сбор данных: спрей по стене в локальном сервере, N ≥ 30 спреев, ≥ 5 оружий.
5. Тренер: MAE(MLP) < MAE(velocity baseline) на held-out, иначе модуль не включается.
6. Живой прогон A: включить `nnRecoil`, сравнить визуально кучность на 30 пуль против аналитики.

## Открытые вопросы (решить при реализации)

- Проверить живьём `m_predictableBaseAngleVel = 0x5C` и оффсеты дыма (`0x1364`, `0x1378`) — сейчас `[DUMP]`, не подтверждены.
- Точный радиус дыма CS2 (`144` — `[MINE]`, подобрать).
- Работает ли `ReadActiveWeaponDefIndex` в текущем билде (используется в ESP, живьём не проверялся отдельно).
- Нужен ли модуль B вообще, если Фаза 0 + гистерезис уже дают стабильный выбор цели.

## Ограничение сборки

Не собирать в `C:\silenzio\_b` (`ninja: failed recompaction: Permission denied`). Использовать `C:\silenzio\build` или временный каталог.
