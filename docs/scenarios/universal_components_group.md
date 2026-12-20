# Универсальные objective-компоненты: `universal_shootmarkers` и `universal_pick_item_task`

Задача: открыть «мишени со здоровьем» и «собрать предметы» для подземелий и миров,
не сломав старые сценарии. Сделано рефакторингом сценариев, а не заплаткой в общем классе.

- Сервер: `kurosio/Teeworlds-MRPG-0.6` (этот репозиторий) — реализовано в исходниках.
- Редактор: `kurosio/Teeworlds-MRPG-0.6-Web` — один патч
  `docs/patches/universal-objectives-web.patch`.

## 1. Было

Оба компонента были привязаны к конкретному классу сценария:

```cpp
class UniversalPickItemTaskComponent final : public Component<CUniversalScenario, ...>
class UniversalShootmarkersComponent    final : public Component<CUniversalScenario, ...>
```

`CUniversalScenario` — сценарий ровно на одного игрока. В подземелье
(`CDungeonScenario : GroupScenarioBase`) и мире (`CWorldScenario : WorldScenarioBase`)
`dynamic_cast` в `Component::Init()` давал `nullptr`, и первое же обращение к `GS()`
роняло сервер. Плюс состояние мишеней (`m_vpShootmarkers`) лежало в конкретном сценарии,
хотя по смыслу это objective-сущность.

## 2. Стало: слои

```
scenarios/
  base/
    scenario_base.h/.cpp          общий раннер шагов + виртуальные вопросы о составе
    scenario_base_player.h/.cpp   один игрок: GetPlayers/ForEachClientID/GetClientsMask/OwnerID
    scenario_base_group.h/.cpp    состав участников: те же ответы из std::set<int>
    scenario_base_world.h/.cpp    состав + фильтр по миру
    component.h                   + IsScenarioAccepted(): компонент знает, подошёл ли сценарий
    component_registry.h          отбрасывает и логирует несовместимые/неизвестные компоненты
  entities/
    personal_door.h/.cpp          (было) персональная дверь
    shootmarker_objective.h/.cpp  (новое) CShootmarkerObjective: мишени одного шага
    item_pickup_objective.h/.cpp  (новое) CItemPickupObjective: дропы одного шага
  impl/
    components/
      player_aware.h              (вынесено из default.h) тонкий миксин над сценарием
      default.h/.cpp              общие компоненты (message, defeat_mobs, ...)
      objectives.h/.cpp           (новое) universal_shootmarkers + universal_pick_item_task
    scenario_universal.h/.cpp     только одиночная механика: персональные двери
```

`scenario_universal.cpp` похудел на ~150 строк: компоненты и вся работа с сущностями
уехали туда, где им место.

## 3. Что именно изменено

### 3.1. `ScenarioBase` отвечает на вопросы о составе (было — `dynamic_cast` в горячем пути)

```cpp
virtual std::vector<CPlayer*> GetPlayers() const;          // {}
virtual void ForEachClientID(const std::function<void(int)>&) const; // {}
virtual int64_t GetClientsMask() const;                    // CmaskAll()
virtual int GetObjectiveOwnerID() const { return -1; }     // владелец objective-сущностей
```

Переопределения: `PlayerScenarioBase` (один CID), `GroupScenarioBase` (набор участников),
`WorldScenarioBase` (набор + фильтр по миру).

Что это дало:

- `ExecuteStepActiveActions()` больше не разветвляется через `dynamic_cast` на каждый
  показ `msg_info`;
- `PlayerAwareComponent` стал тонким: `Scenario()->GetPlayers()`, никакого разбора типа;
- `GetClientsMask()` больше не копирует `std::set<int>` на каждый вызов
  (`GetParticipants()` теперь возвращает `const std::set<int>&`);
- `CmaskOne(m_ClientID)` защищён от `ClientID == -1` (раньше это был сдвиг на -1 — UB).

### 3.2. Objective-сущности вынесены в отдельные классы

`CShootmarkerObjective` (`entities/shootmarker_objective.{h,cpp}`):

- создаёт мишени (`CEntityGroup` + `CPickupEntity`) с маской состава и здоровьем из конфига;
- `SetMask()` обновляет маску только при её изменении (participants меняются редко);
- `GetRemaining()`/`IsCompleted()` — прогресс по живым мишеням без «магии» `weak_ptr` в
  вызывающем коде;
- `Reset()` детерминированно сносит оставшиеся мишени (`MarkForDestroy`).
- Логика попадания (`MARKER_HIT_RADIUS`, взрыв, `CreateDamage`) вынесена в именованную
  функцию `TickMarker()` вместо лямбды на 30 строк.

`CItemPickupObjective` (`entities/item_pickup_objective.{h,cpp}`):

- создаёт по одному персональному дропу на участника, которому предмет ещё нужен
  (нестакающиеся, уже имеющиеся — пропускаются);
- `RefreshLifetime()` держит дроп живым и выкидывает собранные;
- `Reset()` сносит несобранные дропы;
- вся работа с `CEntityDropItem*` инкапсулирована, проверка валидности — через
  `CGameWorld::ExistEntity()`.

Оба класса получают `CGS*` при `Setup()` и **не** хранят ссылку на сценарий: их можно
переиспользовать в любом шаге.

### 3.3. Компоненты — общие, имена — прежние

`impl/components/objectives.h`:

```cpp
DECLARE_COMPONENT_NAME("universal_shootmarkers")     // ScenarioShootmarkersComponent
DECLARE_COMPONENT_NAME("universal_pick_item_task")   // ScenarioPickItemTaskComponent
```

Имена не менялись → существующие `server_data/tutorial_data.json` и `ScenarioData` в БД
работают без миграций. Оба компонента на `PlayerAwareComponent`, то есть одинаково
работают в одиночном сценарии, подземелье и мире.

Поведение целиком задаётся сценарием:

- **одиночный игрок** — мишень привязана к игроку (`GetObjectiveOwnerID()`), дроп один;
- **подземелье/мир** — мишень без владельца (живёт при выходе одного участника), маска
  обновляется каждый тик, дроп персональный на каждого участника.

### 3.4. Стабильность

- **Несовместимый компонент больше не роняет сервер.** `Component::IsScenarioAccepted()`
  + проверка в `ComponentRegistry::Create()`: компонент, которому не подошёл тип
  сценария (например, `universal_door_control` в JSON подземелья), логируется и
  пропускается. Раньше — `nullptr` и краш на первом `GS()`.
- **Пустой список мишеней не подвешивает шаг**: `IsCompleted()` на пустом наборе → шаг
  завершается (как и до рефакторинга).
- **Группа стартует раньше участников** (подземелье регистрирует сценарий с `-1`):
  `universal_pick_item_task` ждёт первого тика с участниками вместо мгновенного `Finish()`.
- **Сущности живут ровно один шаг**: `OnEndImpl()` сносит мишени и несобранные дропы.
  Раньше мишени висели до конца сценария, а дропы оставались лежать после прерывания шага.
- `GetClientsMask()` для одиночного сценария защищён от невалидного `ClientID`.

### 3.5. Оптимизации

- нет `dynamic_cast` в `ExecuteStepActiveActions()` (раз в секунду на шаг);
- нет копирования `std::set<int>` в `GetClientsMask()` (вызывался каждый активный тик);
- `SetMask()` не трогает сущности, если маска не изменилась;
- broadcast objective-текста раз в секунду вместо каждого тика (`message`/`defeat_mobs`
  уже работали так);
- `m_vMarkers.reserve()` при разборе JSON, битый `health <= 0` отбрасывается на этапе
  конструирования, а не в рантайме;
- `Step` больше не копирует `msgInfo` (`std::move`).

## 4. Редактор (`Teeworlds-MRPG-0.6-Web`)

Один патч `docs/patches/universal-objectives-web.patch`:

1. `editor-studio/editor-core/registry.js` — `scenarioModeSchemas.dungeon.componentTypes`
   и `.world.componentTypes`;
2. `editor-studio/api/ai-schema.php` — те же списки для ИИ/MCP-схемы;
3. `editor-studio/SCENARIO_LOGIC.md` — раздел «Universal objectives in group scenarios».

`editor-studio/api/scenario-files.php` править не нужно: оба типа уже в
`scenario_known_component_types()`. Поля компонентов не менялись.

```bash
cd Teeworlds-MRPG-0.6-Web
git apply /path/to/Teeworlds-MRPG-0.6/docs/patches/universal-objectives-web.patch
```

JSON шага остаётся прежним:

```json
{ "type": "universal_pick_item_task", "position": {"x":100,"y":100}, "item": {"id": 5, "value": 1},
  "chat": "Bring me the key", "broadcast": "Objective: pick up the key" }
{ "type": "universal_shootmarkers", "markers": [ {"position": {"x":100,"y":100}, "health": 3} ] }
```

## 5. Как проверить

1. Сборка: `./deploy.sh build release`.
2. Туториал (`server_data/tutorial_data.json`, шаги `part_2_3`, `part_2_4`, `part_2_5`,
   `part_3_3`, все `sequential`): поведение прежнее — предмет появляется у игрока,
   мишени видны и разбиваются, тексты приходят игроку, после шага мишени исчезают.
3. Подземелье: шаг `universal_pick_item_task` с ключом на группу 2–3 игроков — у каждого
   свой дроп, чужой взять нельзя; шаг закрывается после сбора всеми. Шаг
   `universal_shootmarkers` — мишени бьют снаряды любого участника, шаг закрывается после
   уничтожения всех.
4. Мир (`CWorldScenario`) — то же для игроков мира.
5. Прерывание: выйти из подземелья в середине objective — мишени и дропы должны исчезнуть.
6. Несовместимый blueprint: положить `universal_door_control` в JSON подземелья — в логе
   `scenario: component 'universal_door_control' does not support this scenario kind and is
   ignored`, сервер жив.
7. Редактор: в режимах Dungeon/World оба компонента есть в «Add component», сохраняются и
   открываются обратно.
