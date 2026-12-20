# Универсальные objective-компоненты: `universal_shootmarkers` и `universal_pick_item_task`

Задача: открыть «мишени со здоровьем» и «собрать предметы» для подземелий и миров,
не сломав старые сценарии. Сделано рефакторингом сценариев, а не заплаткой в общем классе.

- Сервер: `kurosio/Teeworlds-MRPG-0.6` (этот репозиторий) — реализовано в исходниках.
- Редактор: `kurosio/Teeworlds-MRPG-0.6-Web` — один патч
  `docs/patches/universal-objectives-web.patch`.

## 1. Было

Оба компонента были привязаны к конкретному классу сценария:

```cpp
class UniversalPickItemTaskComponent final : public Component<CUniversalScenario, ...>  // так было
class UniversalShootmarkersComponent    final : public Component<CUniversalScenario, ...>  // так было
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
    component.h/.cpp              IStepComponent + StepComponent (API компонента, без вида сценария)
    component_registry.h          реестр JSON-типов: создание, защита от дублей
    scenario_step.h/.cpp          ScenarioStep: компоненты одного шага, его завершение и таймер
    scenario_base.h/.cpp          раннер: шаги, переходы, вопросы о составе, Bind/Start/Tick/Stop
    scenario_base_player.h/.cpp   один игрок: GetPlayers/ForEachClientID/GetClientsMask/OwnerID
    scenario_base_group.h/.cpp    состав участников: те же ответы из std::set<int>
    scenario_base_world.h/.cpp    состав + фильтр по миру
    scenario_doors.h/.cpp         ScenarioDoors: двери сценария по ключу blueprint
  entities/
    scenario_door.h/.cpp          (новое) CEntityScenarioDoor: одна дверь для всех видов сценария
    shootmarker_objective.h/.cpp  (новое) CShootmarkerObjective: мишени одного шага
    item_pickup_objective.h/.cpp  (новое) CItemPickupObjective: дропы одного шага
  impl/
    components/
      base.h                      базы компонентов: PlayerAwareComponent, ConditionBranchComponent
      actions.h                   «сделал и готово»: сообщения, действия игрока, двери, группы
      conditions.h                «ждёт»: таймеры, условия, гейты (чат, предметы, случайная ветка)
      objectives.h                цель в мире: мишени, дропы, волны мобов, точка активации
      default.h/.cpp              умбрелла-заголовок + единственный список регистрации
    scenario_universal.h/.cpp     blueprint одиночного сценария, своих сущностей нет
    scenario_dungeon.h/.cpp       blueprint подземелья, своих сущностей нет
    scenario_world.h/.cpp         только механика мира: жизни группы, награды, шаги
    scenario_eidolon.h/.cpp       keep-alive сценарий эйдолона (без шагов)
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

- показ `msg_info` больше не разветвляется через `dynamic_cast` на каждый тик;
- `PlayerAwareComponent` стал тонким: `Scenario()->GetPlayers()`, никакого разбора типа;
  (`StepComponent` при этом перестал быть шаблоном — см. §10);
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
  функцию `TickMarker()` вместо лямбды на 30 строк;
- `Snap()` проверяет маску **до** `SnapPickup`/`SnapLaser`, а не после (§13.3): иначе мишень
  одиночного сценария видел весь сервер.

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
static constexpr std::string_view Name = "universal_shootmarkers";   // ScenarioShootmarkersComponent
static constexpr std::string_view Name = "universal_pick_item_task"; // ScenarioPickItemTaskComponent
```

Имена не менялись → существующие `server_data/tutorial_data.json` и `ScenarioData` в БД
работают без миграций. Оба компонента на `PlayerAwareComponent`, то есть одинаково
работают в одиночном сценарии, подземелье и мире.

Поведение целиком задаётся сценарием:

- **одиночный игрок** — мишень привязана к игроку (`GetObjectiveOwnerID()`), дроп один;
- **подземелье/мир** — мишень без владельца (живёт при выходе одного участника), маска
  обновляется каждый тик, дроп персональный на каждого участника.

### 3.4. Стабильность

- **Несовместимый компонент больше не роняет сервер.** Неизвестный `type` логируется и
  пропускается (`ComponentRegistry::Create()`), а «неподходящего вида сценария» с §10 не
  существует: любой компонент работает в любом виде.
- **Пустой список мишеней не подвешивает шаг**: `IsCompleted()` на пустом наборе → шаг
  завершается (как и до рефакторинга).
- **Группа стартует раньше участников** (подземелье регистрирует сценарий с `-1`):
  `universal_pick_item_task` ждёт первого тика с участниками вместо мгновенного `Finish()`.
- **Сущности живут ровно один шаг**: `OnEndImpl()` сносит мишени и несобранные дропы.
  Раньше мишени висели до конца сценария, а дропы оставались лежать после прерывания шага.
- `GetClientsMask()` для одиночного сценария защищён от невалидного `ClientID`.

### 3.5. Оптимизации

- нет `dynamic_cast` при показе `msg_info` (раз в секунду на шаг);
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

## 6. Полная раскладка компонентов (рефакторинг всех компонентов)

`default.h` был файлом на 1276 строк, в котором лежали 17 компонентов, миксин ветвления и
групповые настройки. Раскладка «по одному файлу на тему» (14 заголовков и 6 `.cpp` на 26
компонентов) оказалась мелкой: чтобы найти компонент, приходилось помнить его тему, а новый
компонент каждый раз заводил ещё один файл и ещё одну строку регистрации.

Теперь компоненты разложены **по виду** компонента, а не по одному на файл — четыре
заголовка и один список регистрации:

| Файл | Вид компонента | Признак |
| --- | --- | --- |
| `base.h` | базы | не JSON-тип: `PlayerAwareComponent`, `ConditionBranchComponent` |
| `actions.h` | действие | делает своё дело в первом хуке и зовёт `Finish()` |
| `conditions.h` | ожидание | держит шаг, пока условие не выполнено; решает, когда/куда шаг пойдёт |
| `objectives.h` | цель | создаёт объект в мире (мишени, дропы, мобы, точка), ведёт прогресс, убирает за собой |

Правила, по которым это работает:

- **вид важнее темы**: `quest_action` и `quest_condition` лежат в разных файлах, потому что
  один делает, а другой ждёт; `defeat_mobs` лежит с мишенями, потому что заводит сущности;
- **`Scenario*Component`** — общий компонент, работает в любом виде сценария
  (в его основе `PlayerAwareComponent`, который спрашивает участников у сценария);
- **`Universal*` / `Dungeon*` / `World*`** — исторические имена JSON-типов, а не вид
  сценария: класс за таким именем работает в любом сценарии (§10), префикс остался только
  ради совместимости blueprint-ов;
- **базы** (`base.h`) не регистрируются и не являются компонентами — это только общий код
  для наследников.

| JSON `type` | Заголовок | Класс | База |
| --- | --- | --- | --- |
| `message` | `actions.h` | `ScenarioMessageComponent` | `PlayerAwareComponent` |
| `follow_camera` | `actions.h` | `ScenarioFollowCameraComponent` | `PlayerAwareComponent` |
| `wait` | `conditions.h` | `ScenarioWaitComponent` | `PlayerAwareComponent` |
| `emote` | `actions.h` | `ScenarioEmoteComponent` | `PlayerAwareComponent` |
| `teleport` | `actions.h` | `ScenarioTeleportComponent` | `PlayerAwareComponent` |
| `moving_disable` | `actions.h` | `ScenarioMovingDisableComponent` | `PlayerAwareComponent` |
| `restore_resources` | `actions.h` | `ScenarioRestoreResourcesComponent` | `PlayerAwareComponent` |
| `dynamic_condition` | `conditions.h` | `ScenarioDynamicConditionComponent` | `ConditionBranchComponent` |
| `condition_movement` | `conditions.h` | `ScenarioMovementConditionComponent` | `ConditionBranchComponent` |
| `quest_action` | `actions.h` | `ScenarioQuestActionComponent` | `PlayerAwareComponent` |
| `quest_condition` | `conditions.h` | `ScenarioQuestConditionComponent` | `ScenarioDynamicConditionComponent` (пресет) |
| `branch_random` | `conditions.h` | `ScenarioBranchRandomComponent` | `PlayerAwareComponent` |
| `use_chat_code` | `conditions.h` | `ScenarioUseChatComponent` | `PlayerAwareComponent` |
| `defeat_mobs` | `objectives.h` | `ScenarioDefeatMobsComponent` | `PlayerAwareComponent` |
| `set_group_flags` | `actions.h` | `ScenarioGroupFlagsComponent` | `PlayerAwareComponent` |
| `set_group_lives` | `actions.h` | `ScenarioGroupLivesComponent` | `PlayerAwareComponent` |
| `set_group_spawn` | `actions.h` | `ScenarioGroupSpawnComponent` | `PlayerAwareComponent` |
| `universal_shootmarkers` | `objectives.h` | `ScenarioShootmarkersComponent` | `PlayerAwareComponent` |
| `universal_pick_item_task` | `objectives.h` | `ScenarioPickItemTaskComponent` | `PlayerAwareComponent` |
| `universal_door_control` | `actions.h` | `ScenarioDoorComponent` | `PlayerAwareComponent` |
| `universal_condition_item` | `conditions.h` | `UniversalConditionItemComponent` | `PlayerAwareComponent` |
| `dungeon_door_control` | `actions.h` | `DungeonDoorControlComponent` (наследник `ScenarioDoorComponent`) | `PlayerAwareComponent` |
| `dungeon_activate_point` | `objectives.h` | `DungeonActivatePointComponent` | `PlayerAwareComponent` |
| `dungeon_complete` | `actions.h` | `DungeonCompleteComponent` | `WorldCompleteComponent` (пресет) |
| `world_group_lives` | `actions.h` | `WorldGroupLivesComponent` | `ScenarioGroupLivesComponent` |
| `world_complete` | `actions.h` | `WorldCompleteComponent` | `PlayerAwareComponent` |

Имена JSON не изменились ни у одного компонента: набор из 26 значений `static constexpr std::string_view Name`
совпадает с прежним (сверено диффом списков имён с исходной версией).

### 6.1. Что улучшено по ходу раскладки

- **Два новых виртуальных вопроса вместо `dynamic_cast` в компонентах**:
  `ScenarioBase::IsParticipant(ClientID)` (проверка «свой ли игрок» без построения списка)
  и `ScenarioBase::IsGroupScenario()` (нужен для баланса силы мобов). Оба переопределены
  в `PlayerScenarioBase`/`GroupScenarioBase`.
- **Групповые компоненты перестали молчать**: `set_group_flags/lives/spawn` были на
  `Component<ScenarioBase, ...>` с `dynamic_cast<GroupScenarioBase*>` внутри `OnStartImpl` и
  молча ничего не делали в одиночном сценарии. С §10 состояние (жизни, флаги, точка
  спавна) живёт в `ScenarioBase`, поэтому те же компоненты работают в любом виде сценария.
- **`world_group_lives` больше не копия `set_group_lives`**: класс наследует
  `ScenarioGroupLivesComponent` и меняет только имя (`Name`). Дублирование логики убрано,
  JSON-контракт прежний.
- **Двери сценариев инкапсулированы**: сценарий сам владеет своими дверями
  (`CreateDoor/RemoveDoor/HasDoor`), компонент не лезет во внутреннее поле. В раунде 5 обе
  реализации (персональная и групповая) заменены одной моделью — см. §8.
- **`defeat_mobs` (250 строк) разложен на шаги**: `SpawnMobs`, `ApplyBehaviors`,
  `ApplyDebuffs`, `ApplyDrops` (`JoinStringValues` для строковых списков),
  `DestroyScenarioMob`, `BroadcastObjective` (variadic-хелпер вместо трёх копий цикла
  broadcast). Логика та же, читается сверху вниз.
- **Условия получают список участников аргументом**: `ConditionBranchComponent::EvaluateCondition(const std::vector<CPlayer*>&)` + `TickBranch(vpPlayers)`. Раньше
  `condition_movement` собирала список три раза за тик (проверка, прогресс, таймаут),
  `dynamic_condition` — два раза.
- **Нет деления на ноль при низком `sv_timestamps`/`TickSpeed`**: `TickSpeed()/2` и
  `TickSpeed()/5` в `condition_movement`/`dungeon_activate_point` обёрнуты в
  `std::max(1, ...)`.
- **Broadcast без временного вектора игроков**: `ForEachClientID` вместо
  `Scenario()->GetPlayers()` в `dungeon_activate_point` и `world_complete`
  (и `ForEachScenarioPlayer` вместо ручного цикла по копии вектора в presentation/
  player_actions/conditions/combat).
- **`branch_random`** бросает `random_float(100.0f)` того же RNG вместо `rand() % 100`.
- **`use_chat_code`** проверяет автора через `Scenario()->IsParticipant()` — не строит
  список участников на каждое сообщение в чате.
- **`universal_condition_item`**: `required` без значения трактуется как 1 (раньше
  сравнение `value >= 0` срабатывало сразу, и шаг закрывался на пустом месте; теперь
  отсутствующее поле означает «нужен хотя бы один предмет», как и ожидается в редакторе).
  Оба существующих blueprint-а (`tutorial_data.json`, предметы 40 и 41) явно задают
  `required: 1`, поведение не меняется.
- **Мёртвый код сценариев убран**: `scenario_eidolon` (неиспользуемые `GetOwner`,
  `SendRandomChatMessage`, закомментированные тела, лишний `IEventListener`),
  неинициализированный `ScopedEventListener` в `CDungeonScenario`, пустой
  `OnScenarioStart`, лишний `IEventListener` у `CUniversalScenario`, устаревший
  header guard `SCENARIO_TUTORIAL_H` у `scenario_universal.h`.
- **Пустые шаги больше не теряются**: разбор blueprint (`OnSetupScenario`/`ProcessStep`)
  во всех трёх сценариях одинаков — один вид, одно поведение (первые шаги, пустой `steps`,
  отсутствие `components`).

### 6.2. Как проверить раскладку

```bash
# все имена компонентов на месте (26 штук)
grep -rh "static constexpr std::string_view Name = " src/game/server/core/scenarios/impl/components/*.h | sort

# ни одного dynamic_cast по типу сценария внутри компонентов
grep -rn "dynamic_cast<GroupScenarioBase\*>" src/game/server/core/scenarios/impl/components/ || echo "clean"
```

## 7. API сценариев: как читать и писать код

Четвёртый проход довёл API до состояния «понятно с первого взгляда». Три уровня, каждый со
своим файлом и своей ответственностью:

```
component.h/.cpp       что такое компонент            IStepComponent, StepComponent
scenario_step.h/.cpp   что такое шаг                  ScenarioStep (компоненты + завершение + таймер)
scenario_base.h/.cpp   что такое сценарий             ScenarioBase (шаги, переходы, состав, Bind/Start/Tick/Stop)
```

### 7.1. Компонент

Иерархия ровно такая, как звучит:

```
IStepComponent                              // интерфейс: AttachTo / OnStart / OnActive / OnEnd / IsFinished
└─ StepComponent                            // указатель на ScenarioBase + общие поля + Finish()
   └─ PlayerAwareComponent                  // хелперы по участникам (база всех компонентов)
      └─ ConditionBranchComponent           // «ворота»: условие + pass_step_id/timeout/fail_step_id
```

Что изменилось по сравнению с прошлой версией и почему это читаемее:

| было | стало | почему |
| --- | --- | --- |
| `Component<TBase, TSelf>` (CRTP, `TSelf` нигде не использовался) | `StepComponent` | не нужно повторять имя своего класса в базе |
| `PlayerAwareComponent<TSelf>` | `PlayerAwareComponent` | миксин без «пустого» параметра |
| `ConditionBranchComponent<TSelf>` | `ConditionBranchComponent` | то же |
| `DECLARE_COMPONENT_NAME("message")` | `static constexpr std::string_view Name = "message";` | JSON-имя видно в классе, без поиска макроса |
| `Init(ScenarioBase*)` | `AttachTo(ScenarioBase*)` | называется то, что делает |
| `IsScenarioAccepted()` | — (удалено в §10) | проверять вид сценария больше не нужно |
| `InitBaseJsonField(j)` | `InitCommonFields(j)` | понятно, какие поля общие |

Скелет нового компонента:

```cpp
class MyComponent final : public PlayerAwareComponent   // база всех компонентов
{
	int m_Count {};

public:
	explicit MyComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);              // execution_time / next_step_id (оба опциональны)
		m_Count = j.value("count", 1);
	}
	static constexpr std::string_view Name = "my_component";

private:
	void OnStartImpl() override { /* ... */ Finish(); }
	void OnActiveImpl() override { /* ... */ }
	void OnEndImpl() override { /* ... */ }
};
```

### 7.2. Шаг

`ScenarioStep` забрал у раннера всю «бухгалтерию» шага: у него есть `Start/Tick/End`,
`IsCompleted()` (условие + таймер), `GetBranchTarget()` (куда прыгать) и разбор JSON
(`Setup`). Раннер больше не знает, что такое sequential-компонент:

```cpp
void ScenarioBase::Tick()          // весь раннер, без деталей шага
{
	if(!m_Running || IsFinished()) return;
	if(OnStopConditions()) { Stop(); return; }
	if(OnPauseConditions()) return;

	ScenarioStep* pStep = GetCurrentStep();
	if(!pStep) { Stop(); return; }

	pStep->Tick();                 // сообщение шага + OnActive активных компонентов
	if(pStep->IsCompleted())       // completion_logic + delay
		AdvanceStep();             // branch target или следующий шаг
}
```

Заодно исчезли `ExecuteStepStartActions/ExecuteStepActiveActions/ExecuteStepEndActions/
TryAdvanceSequentialComponent/CanConcludeCurrentStep/SetupStep` — вместо шести методов с
похожими именами осталось четыре осмысленных вызова.

### 7.3. Сценарий

- **Один вход для blueprint.** `SetupFromBlueprint()` — общий разбор формы
  `{"steps": [...]}`, а сам blueprint теперь хранит база (§12.3): `SetBlueprint(json)` в
  конструкторе вида и `OnSetupScenario()` по умолчанию, без копии JSON в каждом классе.
  `ProcessStep` и проверки JSON ушли в базу (раньше один и тот же код был скопирован
  трижды, с мелкими расхождениями).
- **Явный жизненный цикл.** `Bind(pGS, id)` → `Start()` → `Tick()`/`Stop()` — публичный
  «runner API» с документацией вместо `friend class CScenario*Manager` и прямых записей в
  `m_pGS/m_ClientID/m_ScenarioID` из менеджеров. На каждый вид — свой `Bind...`:
  `BindToClient(pGS, CID, id)` и `BindToWorld(pGS, worldID)`.
- **Один вопрос — один метод.** `GetPlayers` / `ForEachClientID` / `GetClientsMask` /
  `IsParticipant` / `IsGroupScenario` / `GetObjectiveOwnerID`; `GetClientsMask()` по
  умолчанию возвращает 0 (у сценария без участников некого упоминать), а не «все клиенты».
- **Время — через хелперы.** `IsTickOf(N)` / `IsSecondBoundary()` / `IsHalfSecondBoundary()`
  вместо `Server()->Tick() % Server()->TickSpeed()` в каждом компоненте. Деление на ноль
  при `sv_timestamps = 0` теперь невозможно по построению (`GetSafeInterval`).
- **Нет мёртвого API.** Убраны `Flag`-и (`FLAG_REPEATABLE` никогда не читался), `m_Flags`,
  `HasFlag`, седьмой аргумент конструктора, который ни на что не влиял.

### 7.4. Реестр

`ComponentRegistry` получил точные сообщения и защиту от дублей:

- `Register<T>()` читает `T::Name`, при повторе JSON-типа пишет в лог и оставляет первый
  класс (раньше второй молча затирал первый);
- `Create(name, json, scenario)` ищет по `std::map<std::string, ..., std::less<>>` — без
  временной строки на каждый компонент шага (ключ приходит как `std::string_view`);
- неизвестный тип и неподходящий вид сценария логируются и пропускаются: битый blueprint
  не может уронить сервер.

### 7.5. Что проверять при ревью компонента

1. Класс наследует `PlayerAwareComponent` — единственную базу компонентов; вид сценария в
   типе компонента не участвует (§10).
2. `Name` совпадает с JSON-типом в `server_data/*.json` и в редакторе.
3. Конструктор читает только свои поля и зовёт `InitCommonFields(j)`.
4. В `OnStartImpl/OnActiveImpl/OnEndImpl` есть ровно то, что происходит в этот момент;
   завершение — `Finish()`.
5. Периодические сообщения — через `Scenario()->IsSecondBoundary()`, маркеры — через
   `Scenario()->IsHalfSecondBoundary()`.

## 8. Единая модель дверей (раунд 5)

### 8.1. Было

Дверей в сценариях было две штуки, и обе делали одно и то же:

| | одиночный сценарий | подземелье |
| --- | --- | --- |
| сущность | `CEntityPersonalDoor` | `CEntityGroupDoor` |
| владелец | `std::map` внутри `CUniversalScenario` | `std::map` внутри `CDungeonScenario` |
| кому мешает | одному `ClientID` (проверка в `Snap`/`Tick` по полю `m_ClientID`) | всем участникам (`std::set` группы) |
| API сценария | `CreatePersonalDoor/RemovePersonalDoor` | `CreateGroupDoor/RemoveGroupDoor` |

Различий по сути два: «кто именно» и «где лежит карта». Остальное — построение стены
(`FillLengthWall` + `SetDoorFromToCollisionAt`), пометка персонажа (`SetDoorHit`) и лазер
двери — было скопировано. Мир (`CWorldScenario`) дверей не имел вовсе, хотя это ровно тот
же случай, что и подземелье.

Третья, «общая» копия лежала отдельно — `CEntityBaseDoor` в
`core/entities/logic/base_door.{h,cpp}`; именно её создавало подземелье
(`CDungeonScenario::CreateGroupDoor`). При этом три схемы расходились в деталях:

| | `CEntityPersonalDoor` | `CEntityBaseDoor` (подземелье) |
| --- | --- | --- |
| тип сущности | `ENTTYPE_BOT_DOOR` | `ENTTYPE_DEFAULT_DOOR` |
| номер тайла | `TEAM_ALL` (общий) | `GetID()` (свой у двери) |
| пометка персонажа | `SetDoorHit()` → `TEAM_ALL` | `SetDoorHit(GetID())` |
| кто помечается | только владелец (`m_ClientID`) | все персонажи рядом |
| снятие тайлов | нет | нет |

`TEAM_ALL` как номер тайла — это общий канал: любая другая дверь, помеченная тем же
значением, становится солидной для того же персонажа. `CEntityBaseDoor` удалён вместе с
`CEntityPersonalDoor`: их роль играет один `CEntityScenarioDoor`, у которого номер тайла
всегда `GetID()`.

Единственное наблюдаемое следствие смены типа сущности: дверь сценария теперь видна
скиллу атаки-телепорта (`CGameWorld::IntersectClosestDoorEntity` ищет
`ENTTYPE_DUNGEON_DOOR`/`ENTTYPE_DEFAULT_DOOR`, а `ENTTYPE_BOT_DOOR` не искал). Это
последовательнее: сквозь солидную для игрока дверь телепорт и не должен проходить.

### 8.2. Стало: одна сущность, дверь — стена мира

```cpp
// entities/scenario_door.h
class CEntityScenarioDoor final : public CEntity
{
public:
    CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos);
    ~CEntityScenarioDoor() override;        // снимает свои тайлы коллизии
    void Tick() override;                   // SetDoorHit каждому персонажу на отрезке
    void Snap(int SnappingClient) override; // лазер видят все клиенты
};
```

Ключевое свойство: сущность **не знает**, в каком сценарии она живёт, — и для этого ей не
нужна маска клиентов. Сценарная дверь ведёт себя как остальные двери игры
(`CEntityHouseDoor`, `CEntityDungeonWaitingDoor` в `worldmodes/dungeon/entities/waiting_door.cpp`):
помечает `SetDoorHit(GetID())` **каждого** персонажа, который стоит на отрезке, и рисует лазер
всем клиентам. Поэтому `universal_door_control` работает в любом виде сценария, и это не
«фича на будущее»: компонент стал `PlayerAwareComponent` и перестал требовать конкретный класс.

Почему маска здесь была ошибкой — §8.7; какими были симптомы — §13.2.

### 8.3. Кто владеет дверями

Дверь принадлежит сценарию, а не шагу: шаг создаёт её по `key`, следующий шаг удаляет по
тому же `key`. Владение вынесено в `ScenarioDoors` (`base/scenario_doors.{h,cpp}`):

```cpp
class ScenarioDoors
{
public:
    bool Create(CGameWorld* pGameWorld, const std::string& Key, vec2 Position);
    bool Remove(std::string_view Key);
    bool Has(std::string_view Key) const;
    void Clear();                       // Stop() сценария
    bool IsEmpty() const;
private:
    std::map<std::string, std::unique_ptr<CEntityScenarioDoor>, std::less<>> m_DoorsByKey;
};
```

- карта одна и лежит в `ScenarioBase` (`m_Doors`), поэтому `Player/Group/World`-сценарии
  больше не держат по своей копии;
- `ScenarioBase::CreateDoor/RemoveDoor/HasDoor` — единственный публичный вход;
- дверь не «догоняет» состав участников: она ни от кого не зависит, поэтому ни `SetClientMask`,
  ни пересчёта маски в `ScenarioBase::Tick()` больше нет (§8.7);
- `ScenarioBase::Stop()` вызывает `m_Doors.Clear()`: после сценария на карте не остаётся
  ни сущностей, ни тайлов.

### 8.4. Тайлы коллизии убирает сама дверь

Дверь — это `TILE_STOPA` с номером, равным `GetID()` сущности. Учебник сценариев ломался на
этом дважды: тайлы живут дольше сущности, и после `RemoveDoor` в карте оставался «фантомный»
блок, а новая дверь с переиспользованным snap-id становилась солидной ещё и на старом месте.

Поэтому единственное место, где дверь снимается, — её деструктор:

```cpp
CEntityScenarioDoor::~CEntityScenarioDoor()
{
    if(auto* pGS = GS(); pGS && pGS->Collision())
        pGS->Collision()->ClearDoorFromToCollisionAt(m_Pos, m_PosTo, GetID());
}
```

`CCollision::ClearDoorFromToCollisionAt(From, To, Number)` — новый метод рядом с
`SetDoorFromToCollisionAt`: он проходит по ограничивающему прямоугольнику отрезка и снимает
только тайлы с этим `Number`, не трогая чужие двери и стены. Любой путь удаления
(`RemoveDoor`, замена двери по тому же `key`, `Stop()` сценария, разрушение сценария)
проходит через деструктор, поэтому «забыть почистить» больше нельзя.

### 8.5. Геометрия берётся из карты

Blueprint задаёт только позицию: `position`. Форма двери (вниз до ближайшей стены) — это
свойство карты, а не сценария, и она одинакова у дверей домов и входа в подземелье.
Поэтому сканирование (`FillLengthWall(vec2(0, -1), …)`) зашито в сущность, а поля
`direction`/`length` в JSON не появлялись.

### 8.6. JSON-контракт не изменился

```json
{ "type": "universal_door_control", "key": "door_1_1",
  "position": { "x": 1049, "y": 1009 }, "action": "create" }
{ "type": "universal_door_control", "key": "door_1_1", "action": "remove",
  "next_step_id": "part_1_2" }
{ "type": "dungeon_door_control", "key": "door_2", "action": "remove" }
```

- поля те же: `key` (обязательное), `position` (для `create`), `action` (`create` по
  умолчанию / `remove`), плюс общие `next_step_id`/`timeout` из `InitCommonFields`;
- `dungeon_door_control` остался отдельным именем, но это наследник без собственной логики
  (`DungeonDoorControlComponent : ScenarioDoorComponent`, меняется только `Name`) — два
  имени не могут разъехаться;
- пустой `key` по-прежнему означает «ничего не делать» и сразу `Finish()`: анонимную дверь
  нельзя было бы удалить.

### 8.7. Раунд 12: почему маска у двери была ошибкой

Дверь с маской — это препятствие, которое существует для одних персонажей и не существует
для других. Одного `CmaskIsSet` в `Tick()` хватило на два бага из трёх в отчёте:

| симптом | механика |
| --- | --- |
| моб ушёл через закрытую дверь в комнату, куда игроку нельзя, и objective «осталось убить 1 моба» больше не завершается | `Tick()` помечал только персонажей, у которых есть `CPlayer` в маске; моб — бот-клиент **вне** маски, значит `m_vDoorHitSet` у него пуст и `ApplyMoveRestrictions` его пропускает |
| в одиночном сценарии второй игрок проходит сквозь дверь первого | то же самое: у второго игрока свой сценарий и своя маска, дверь первого его не помечает |

Правило, которое теперь записано в коде: **солидность — свойство мира, а не подписчика.**
Если дверь физически стоит на карте, она останавливает всё, что по ней идёт; «кто её видит» —
отдельный вопрос, и у сценарной двери ответ «все», как у дверей домов. Маска остаётся там,
где она и нужна: в **видимости** objective-сущностей (§13.3) и в проверках «кто участвует»
(урон, награды, телепорты).

Вместе с маской ушли: `ScenarioDoors::SetClientMask`, пересчёт маски участников в
`ScenarioBase::Tick()` на каждый тик, поле `CEntityScenarioDoor::m_ClientMask` и параметр
`ClientMask` у `CreateDoor`. Сама дверь стала короче на треть.

### 8.8. Две двери на одной стене — это одна стена

Снять маску оказалось половиной дела: на одном и том же учебнике у двух игроков дверь стоит
буквально в одной и той же точке карты, а карта коллизий хранит **один номер двери на тайл**:

```cpp
// collision.cpp
m_pDoor[Index].m_Number = Number;   // SetDoorFromToCollisionAt — перезаписывает номер
```

Отсюда «одна дверь на два сценария»: вторая дверь перезаписывает номер тайлов своей
`GetID()`, и стена принадлежит только ей. Пока обе двери стоят — всё в порядке (обе помечают
всех персонажей, номер на тайле есть у каждого в `m_vDoorHitSet`). Но когда **вторая** дверь
удаляется (шаг закончился), её `ClearDoorFromToCollisionAt` снимает тайлы, хотя первая дверь
всё ещё стоит сущностью и рисует лазер: стены больше нет, и сквозь неё проходят оба игрока.

Поэтому деструктор двери не просто снимает свои тайлы, а передаёт стену соседу:

```cpp
pGS->Collision()->ClearDoorFromToCollisionAt(m_Pos, m_PosTo, GetID());

// тайл хранит один номер: стена, построенная двумя сценариями, принадлежит той двери,
// которая записала номер последней — уцелевшая записывает его заново
if(auto* pTwin = FindDoorOnSameColumn())
    pTwin->BuildCollision();
```

- дверь вертикальна, поэтому она пишет тайлы в одной колонке карты — «сосед» это любая
  другая сценарная дверь в той же колонке (`TileCoordinate(x)`, шаг 32);
- `BuildCollision()` идемпотентна: сосед, который эти тайлы не трогал, просто перезапишет свои;
- порядок удаления не важен: сначала снимаются свои тайлы (`Clear` по своему номеру), потом
  уцелевшая дверь пишет номер заново, и в `m_vDoorHitSet` персонажей рядом её номер уже есть
  с прошлого тика — кадра «открытой стены» нет;
- когда удаляется последняя дверь, соседа нет и стена исчезает совсем — как и должно быть;
- поверх этого `Tick()` раз в тик проверяет головной тайл стены (`GetDoorTile`): если тайлы
  пусты, дверь записывает их заново. Это дешёвая страховка от правила «нарисованная дверь
  всегда солидна» — один `GetPureMapIndex` + `GetDoorTile` на дверь за тик.

### 8.9. Что проверить

```bash
# сущностей двери и «базовых» дверей ровно одна
grep -rn "SetDoorFromToCollisionAt" src/game/server/core/scenarios

# обе JSON-имена регистрируются, дублей нет
grep -rn "ComponentRegistrar<.*Door" src/game/server/core/scenarios

# тайлы снимаются вместе с сущностью, и стена передаётся уцелевшей двери
grep -rn "ClearDoorFromToCollisionAt\|FindDoorOnSameColumn" src/
```

## 9. Как добавить новый компонент

Три шага, и ни одного нового файла:

1. **Написать класс** в заголовке своего вида — `actions.h` (делает и завершается),
   `conditions.h` (ждёт и решает, когда шаг продолжится) или `objectives.h` (заводит объект
   в мире и ведёт его прогресс). Основа — `PlayerAwareComponent` из `base.h`; вид сценария в
   типе компонента не участвует, так что один и тот же компонент работает в учебнике, в
   подземелье и в мире (§10).
2. **Дать имя** — `static constexpr std::string_view Name = "<json type>"`. Это ровно то,
   что редактор пишет в blueprint; больше нигде строка не повторяется.
3. **Добавить строку** в `components/default.cpp` —
   `template struct ComponentRegistrar<MyComponent>;` в секцию своего заголовка.

Скелет (первый хук решает всё):

```cpp
/**
 * @class ScenarioGreetComponent
 * @brief Says hello to every participant and ends immediately.
 *
 * JSON: text (string).
 */
class ScenarioGreetComponent final : public PlayerAwareComponent
{
	std::string m_Text {};

public:
	explicit ScenarioGreetComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);              // next_step_id / timeout из blueprint
		m_Text = j.value("text", "");
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "greet";

private:
	void OnStartImpl() override
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer) { GS()->Chat(pPlayer->GetCID(), m_Text.c_str()); });
		Finish();
	}
};
```

Что выбрать по hooks:

| Хук | Когда использовать |
| --- | --- |
| `OnStartImpl` | эффект нужен один раз, в начале шага (сообщение, телепорт, дверь, флаг) |
| `OnActiveImpl` | нужно ждать/следить каждый тик (условия, цели, камера, «пока предмет не собран») |
| `OnEndImpl` | нужно убрать за собой (снять камеру, отписать листенер, снести сущности) |

Правила, которые не стоит нарушать:

- `Finish()` вызывается **один раз** и только там, где шаг действительно готов идти дальше;
- участников берём через `ForEachScenarioPlayer` / `ForEachClientID`, а не через
  `dynamic_cast` и не через ручной перебор клиентов;
- сущности, которые компонент создал, он же и убирает (`OnEndImpl` / деструктор):
  шаг может быть прерван в любой момент;
- периодические сообщения — по `Scenario()->IsSecondBoundary()`, чтобы не спамить каждый тик;
- JSON-поля читаются только свои, через `j.value(..., default)`; отсутствие поля не должно
  ронять сервер.

Проверка после добавления:

```bash
# имя попало в реестр (26 было, стало 27)
grep -rh "static constexpr std::string_view Name = " src/game/server/core/scenarios/impl/components/*.h | sort
# класс зарегистрирован ровно один раз
grep -rn "ComponentRegistrar<ScenarioGreetComponent>" src/game/server/core/scenarios/impl/components/default.cpp
```

## 10. Все компоненты работают в любом виде сценария (раунд 6)

### 10.1. Было

Вид сценария был частью типа компонента:

```cpp
class ScenarioGroupLivesComponent  final : public StepComponent<GroupScenarioBase>  // только группа
class DungeonCompleteComponent     final : public StepComponent<CDungeonScenario>   // только подземелье
class WorldCompleteComponent       final : public StepComponent<CWorldScenario>     // только мир
class UniversalConditionItemComponent final : public StepComponent<PlayerScenarioBase> // только один игрок
```

`StepComponent<TScenario>` делал `dynamic_cast` в `AttachTo`, а `ComponentRegistry::Create()`
спрашивал `SupportsScenario()` и **выбрасывал** компонент с записью в лог, если сценарий не
того вида. Из-за этого:

- нельзя было поставить в подземелье «собрать предметы» под именем
  `universal_condition_item`, хотя по смыслу это просто «у каждого участника есть предмет»;
- «завершить сценарий» существовало двумя несвязанными компонентами — `dungeon_complete`
  (дёргает `FinishDungeon()` у контроллера) и `world_complete` (звук + награды);
- жизни, флаги взаимодействия и точка спавна лежали в `GroupScenarioBase`, то есть у
  одиночного сценария их просто не было;
- в каждом `.cpp` компонента нужно было тянуть заголовок конкретного сценария.

### 10.2. Стало: вид сценария — не забота компонента

Отображение «компонент → сценарий» убрано полностью:

| | было | стало |
| --- | --- | --- |
| база | `StepComponent<TScenario>` | `StepComponent` (без шаблона) |
| привязка | `dynamic_cast<TScenario*>` | `m_pScenario = pScenario` |
| проверка вида | `SupportsScenario()` + отказ в реестре | нет: вид сценария компонент не интересует |
| `Scenario()` | `TScenario*` | `ScenarioBase*` |

Всё, что нужно компоненту, спрашивается у `ScenarioBase` — одинаково для всех видов:

| Возможность | API | Кто это делает |
| --- | --- | --- |
| участники | `ForEachClientID` / `IsParticipant` | переопределено в `Player`/`Group`/`World` |
| список и маска участников | `GetPlayers` / `GetClientsMask` | выводятся из `ForEachClientID` в базе (§11) |
| двери | `CreateDoor` / `RemoveDoor` / `HasDoor` | общая модель (§8) |
| жизни | `GetLives` / `SetLives` / `AddLives` / `ConsumeLife` | расходует режим (подземелье, мир) |
| флаги взаимодействия | `SetScenarioFlags` / `HasScenarioFlag` | читает `CCharacter` для любого сценария |
| точка спавна | `SetSpawnPos` / `GetSpawnPos` / `ResetSpawnPos` | читает `CPlayer::TryRespawn` |
| награды за завершение | `SetCompletionRewards` / `GetCompletionRewards` | заполняет тот, кто запустил сценарий |
| завершение | `CompleteScenario()` → `OnScenarioComplete()` | вид решает, что значит «завершено» |

`GroupScenarioBase` после этого хранит только набор участников, `PlayerScenarioBase` — один
cid; ни один компонент не знает ни одного из этих классов.

### 10.3. Что это дало каждому компоненту

- `set_group_lives` / `world_group_lives` — одно и то же поведение в любом сценарии (в
  одиночном просто нет того, кто тратит жизни);
- `set_group_flags` — работает и в учебнике: `HasScenarioFlagForPlayer()` спрашивает
  сценарий игрока, затем группу, затем мир (раньше — только два последних);
- `set_group_spawn` — точка возрождения теперь учитывается и у одиночного сценария
  (`CPlayer::TryRespawn` спрашивает `ScenarioPlayerManager`);
- `universal_condition_item` — «у каждого участника есть N предметов»; для одного игрока это
  ровно прежнее поведение, для группы — общая цель; пустой состав не закрывает шаг;
- `dungeon_complete` и `world_complete` — оба зовут `Scenario()->CompleteScenario()`: сценарий
  сам решает, что делать (`CDungeonScenario::OnScenarioComplete()` завершает забег и
  награждает группу), а звук и награды `world_complete` выдаёт одинаково везде. Завершение
  срабатывает в тот же тик: шаг закрывается (`OnEnd` у всех его компонентов), затем сценарий
  останавливается — то есть `complete` не ждёт остальных компонентов шага;
- `dungeon_activate_point` — тот же код, что и раньше, теперь честно работает в любом виде.

### 10.4. Упрощения по ходу

- `IStepComponent` похудел на один виртуальный метод (`SupportsScenario`), `Create()` — на
  одну ветку и один лог;
- `StepComponent` перестал быть шаблоном: три метода (`Scenario`/`GS`/`Server`) вынесены в
  `component.cpp`, потому что им нужен полный тип `ScenarioBase`;
- состояние сценария (`m_Lives`, `m_ScenarioFlags`, `m_SpawnPos`, `m_vRewards`) переехало в
  `ScenarioBase` из `GroupScenarioBase` — один набор полей вместо «есть у группы, нет у
  одиночного игрока»;
- `CWorldScenario` лишился `RewardEntry`/`SetContextRewards`/`GetContextRewards` — награды
  стали общим свойством сценария (`ScenarioBase::RewardEntry`);
- добавлен `CScenarioPlayerManager::GetActiveScenarioByPlayer()` — одна точка, где общий код
  игры узнаёт сценарий одного игрока (раньше такой возможности не было вовсе).

### 10.5. Что проверить

```bash
# ни один компонент не типизирован по виду сценария
grep -rn "StepComponent<\|SupportsScenario" src/game/server/core/scenarios
# регистрация: все 26 имён на месте
grep -rh "static constexpr std::string_view Name = " src/game/server/core/scenarios/impl/components/*.h | sort
# состояние сценария живёт в базе
grep -n "GetLives\|GetSpawnPos\|GetCompletionRewards\|CompleteScenario" src/game/server/core/scenarios/base/scenario_base.h
```

## 11. Оптимизация API: один примитив участия и обход без аллокаций (раунд 7)

### 11.1. Было

- каждый вид сценария переопределял **четыре** вопроса об участниках
  (`GetPlayers`, `ForEachClientID`, `GetClientsMask`, `IsParticipant`) — три из них были
  копиями одного и того же обхода;
- условие шага (`dynamic_condition`, `condition_movement`, `quest_condition`) на каждом тике
  собирало `std::vector<CPlayer*>` и потом гоняло по нему `std::count_if` / `std::all_of` /
  `std::any_of`, то есть аллоцировало в горячем пути и обходило участников по нескольку раз
  ради «есть ли хоть один» и «все ли»;
- проверка состояния квеста была написана дважды (в `dynamic_condition` и в
  `quest_condition`) вместе со своим `enum` и своим парсером;
- `ScenarioBase::Tick()` каждый тик считал маску участников ради синхронизации дверей — даже
  когда дверей у сценария нет вообще;
- `ScenarioStep` трижды повторял одну и ту же ветку «все компоненты / только активный»
  (`Start`, `Tick`, `End`);
- правило «смерть тратит жизнь группы, иначе участник выбывает» было скопировано в
  подземелье и в мир.

### 11.2. Стало

| Что | Как теперь |
| --- | --- |
| вопросы об участниках | вид переопределяет только `ForEachClientID` (и `IsParticipant`); `GetPlayers` / `GetClientsMask` считаются один раз в `ScenarioBase` |
| обход участников в компонентах | `GetParticipants()` → `ScenarioParticipants` — view из двух указателей: `ForEach`, `Count`, `CountIf`, `Any`, `All`, `Empty`; ни одной аллокации |
| условия шага | `EvaluateCondition(const ScenarioParticipants&)` и `TickBranch(...)`: один и тот же view на условие, таймаут и текст прогресса |
| состояние квеста | один `EQuestConditionState` + `ParseQuestConditionState()` + `IsQuestInState()` на оба компонента |
| двери | маска участников для дверей не считается вовсе — дверь стена мира (§8.7) |
| жизненный цикл шага | `ScenarioStep::ForEachRunningComponent()` — одно правило на `Start`/`Tick`/`End` |
| жизни группы | `GroupScenarioBase::SpendParticipantLife()` — правило живёт в одном месте, режим только пишет в чат |

### 11.3. Что это меняет для того, кто пишет компонент

```cpp
void OnActiveImpl() override
{
	const auto Participants = GetParticipants();   // без аллокаций
	if(Participants.Empty())                       // пустой состав не закрывает шаг
		return;

	if(Participants.All([](CPlayer* pPlayer) { return pPlayer->GetItem(ITEM_ID)->HasItem(); }))
		Finish();
}
```

`GetPlayers()` остался для тех случаев, где нужен именно список (например, выдать каждому
участнику свой дроп) — но его зовут один раз за шаг, а не каждый тик.

### 11.4. Что не изменилось

- имена и поля JSON: все 26 `type` и их поля прежние;
- поведение шагов, таймаутов, ветвлений, дверей, наград и завершения;
- формат логов реестра (`unknown component type`, дубликат имени).

### 11.5. Что проверить

```bash
# вид переопределяет только примитив участия
grep -rn "ForEachClientID\|GetPlayers() const override\|GetClientsMask() const override" src/game/server/core/scenarios/base
# в горячем пути условий нет вектора участников
grep -rn "const std::vector<CPlayer\*>& vpPlayers" src/game/server/core/scenarios/impl
# один источник правды для состояния квеста
grep -rn "IsQuestInState" src/game/server/core/scenarios/impl/components
```

## 12. Универсальные компоненты и пресеты (раунд 8)

### 12.1. Одно поведение — один класс

После §10 все компоненты уже работали в любом виде сценария, но legacy-имена из
dungeon/world-blueprint-ов оставались отдельными классами с копией логики, а четыре «гейта»
повторяли один и тот же каркас. Теперь действует правило: **поведение пишется один раз,
legacy-имя — это пресет универсального класса**, который меняет только имя в JSON (и, если
надо, пару значений по умолчанию).

| legacy `type` | универсальный компонент | отличие |
| --- | --- | --- |
| `dungeon_door_control` | `universal_door_control` | нет |
| `world_group_lives` | `set_group_lives` | нет |
| `dungeon_complete` | `world_complete` | без звука и наград (как было) |
| `quest_condition` | `dynamic_condition` | пресет `quest_state`, `step = -1`, тихий прогресс |

`dungeon_complete` больше не «второй завершающий компонент», а `class DungeonCompleteComponent
final : public WorldCompleteComponent` с выключенными эффектами; `quest_condition` — это
`class ScenarioQuestConditionComponent final : public ScenarioDynamicConditionComponent`,
конструктор которого дописывает в JSON пресет (`condition_type = quest_state`) и передаёт его
общему конструктору. Ни одна строка условий не дублируется.

### 12.2. Единый интерфейс гейта

`PlayerAwareComponent` и `ConditionBranchComponent` теперь дают всё, что нужно условию, чтобы
не повторять каркас:

| Что | Где | Зачем |
| --- | --- | --- |
| `GetParticipants()` → `ScenarioParticipants` | `PlayerAwareComponent` | обход без аллокаций: `ForEach`, `Count`, `CountIf`, `Any`, `All`, `None` |
| `MatchesParticipants(Pred)` | `PlayerAwareComponent` | сразу учитывает `entire_group` (§12.3) |
| `BroadcastToParticipants(priority, fmt, ...)` | `PlayerAwareComponent` | одна строка на участника, формат `{}` как у сервера |
| `IsCharacterNear(...)` | `PlayerAwareComponent` | общая проверка «персонаж в радиусе» для зон и точек захвата |
| `BroadcastObjective(fmt, ...)` | `ConditionBranchComponent` | та же строка + ` Time left: Ns`, если у гейта есть `timeout` |
| таймер гейта | `ConditionBranchComponent` | `OnStartImpl()` у базы `final`: забыть `StartBranchTimer()` больше нельзя |

Отсюда: `dynamic_condition`, `condition_movement`, `quest_condition` и
`dungeon_activate_point` отличаются только предикатом и текстом, а не каркасом. Проверки
квеста, «все/любой участник», «N из M в зоне» и текст с таймером написаны один раз.

### 12.3. Общие поля шага и компонента

`entire_group` переехал в `StepComponent::InitCommonFields()`, рядом с `execution_time` и
`next_step_id`: это свойство не гейта, а любого компонента, который проверяет участников, и
теперь оно читается в одном месте.

`ScenarioBase` хранит blueprint: `SetBlueprint(json)` в конструкторе вида и
`OnSetupScenario()` по умолчанию вызывает `SetupFromBlueprint(m_Blueprint)`. Из
`CDungeonScenario`, `CWorldScenario` и `CUniversalScenario` ушли поле `m_JsonData` и метод
`OnSetupScenario()` — три копии одного и того же кода больше нет.

### 12.4. Мёртвый код и читаемость

- `ConditionPriority` / `m_Priority` удалены: значение всегда было `CONDITION_AND_TIMER`,
  ветка «условие ИЛИ таймер» недостижима. Правило сформулировано в одном месте —
  `delay` это *дополнительное* требование, а не альтернатива (`ScenarioStep::IsCompleted()`);
- `ScenarioBase::Tick()` не считает маску участников: с раунда 12 дверям она не нужна
  вовсе (§8.7), а остальным — только по запросу;
- `ForEachScenarioClientID` удалён: все трансляции идут через `BroadcastToParticipants`, и у
  компонента остался один способ дойти до игрока;
- имена приведены к одному правилу (`m_Value`, `m_pScenario`, `m_vMarkers`, `...ID`):
  `m_vDoors` → `m_Doors`, карта дверей → `m_DoorsByKey`, `m_bIsFinished` → `m_Finished`,
  `m_GroupSpawnPos` → `m_SpawnPos`, `m_MsgInfo` → `m_Message`, `m_DelayTick` → `m_DelayTicks`,
  `m_Action` (текст) → `m_ActionText`; в `scenario_base_group.cpp` убраны два поиска по
  множеству на один `insert`.

### 12.5. Совместимость

- 26 JSON-имён и все поля прежние; `tutorial_data.json`, `dungeon_data.json` и world-blueprint-ы
  читаются без изменений;
- поведение шагов, таймаутов, ветвлений, дверей, жизней, наград и завершения не изменилось;
  тексты objective-строк совпадают байт-в-байт (суффикс ` Time left: {}s` дописывается к
  формату, а не к результату);
- `dungeon_complete` по-прежнему завершает сценарий без звука и наград;
- единственное наблюдаемое изменение — `quest_condition` принимает те же необязательные поля,
  что и `dynamic_condition` (`invert`, `show_progress`, `check_once`), которых у него раньше
  не было.

### 12.6. Что проверить

```bash
# пресеты: ни одного второго "завершающего" или "квестового" класса с логикой
grep -n "class DungeonCompleteComponent\|class ScenarioQuestConditionComponent" -A 12 \
  src/game/server/core/scenarios/impl/components/*.h
# единый интерфейс гейта
grep -rn "MatchesParticipants\|BroadcastObjective\|IsCharacterNear" src/game/server/core/scenarios/impl/components
# blueprint живёт в базе
grep -rn "m_JsonData\|SetBlueprint" src/game/server/core/scenarios
# мёртвый приоритет условия не вернулся
grep -rn "ConditionPriority\|CONDITION_OR_TIMER" src/ || echo "ok"
```

## 13. Раунд 12: сценарные объекты в общем мире (три бага и весь класс)

### 13.1. Что пришло из игры

| # | симптом из отчёта | компоненты |
| --- | --- | --- |
| 1 | моб прошёл через закрытую дверь подземелья в комнату, куда игроку нельзя, и objective «осталось убить 1 моба» больше не завершается | `defeat_mobs` + `universal_door_control` |
| 2 | в одиночном сценарии второй игрок прошёл сквозь дверь, у которой стоял первый, «как будто одна дверь на два сценария» | `universal_door_control` |
| 3 | в одиночном сценарии видны shootmarkers других игроков | `universal_shootmarkers` |

Общее у всех трёх одно: сценарий создаёт сущность в **общем** мире сервера и рассчитывает,
что мир сам разберётся, кому она принадлежит. Мир не разбирается — ему никто не сказал, а
сказано было только половине сущностей и только в одном месте (`CBaseEntity::Snap`).

### 13.2. Баги 1 и 2: маска на физическом препятствии

`CEntityScenarioDoor::Tick()` помечал дверью только тех персонажей, у которых есть `CPlayer`
и чей cid входит в `m_ClientMask`:

```cpp
// было
const CPlayer* pPlayer = pChar->GetPlayer();
if(!pPlayer || !CmaskIsSet(m_ClientMask, pPlayer->GetCID()))
    continue;
```

Моб подземелья — это бот-клиент (`GS()->CreateBot(TYPE_BOT_MOB, ...)`), а `GetClientsMask()`
строится по участникам сценария (§11), то есть **без** мобов. Условие ложно → `SetDoorHit`
не вызывается → `m_vDoorHitSet` пуст → `ApplyMoveRestrictions` пропускает моба сквозь
`TILE_STOPA` двери. Ровно так же проходит второй игрок: у него свой сценарий, своя маска, и
дверь первого его не помечает.

Решение (§8.2, §8.7) — убрать маску у двери совсем: дверь помечает каждого персонажа на
отрезке, как это делают двери домов и вход в подземелье. Заодно исчезли `SetClientMask`,
пересчёт маски в `ScenarioBase::Tick()` и параметр `ClientMask` в `CreateDoor`.

### 13.2.1. Баг 2, вторая половина: стена принадлежала одной из двух дверей

Снятия маски не хватило, и отчёт пришёл снова: на одном учебнике два игрока проходят сквозь
закрытую дверь «как будто она у них одна на двоих». Это буквально так: у двух игроков дверь
одного шага стоит в одной и той же точке карты, а `CCollision` хранит **один номер двери на
тайл** — вторая дверь перезаписывает номер тайлов своей `GetID()`, и стена принадлежит только
ей. Пока обе стоят, всё закрыто (обе помечают всех), но когда вторая дверь удаляется, её
`ClearDoorFromToCollisionAt` снимает тайлы — и у первой двери стены больше нет, хотя сущность
стоит и лазер рисуется. Отсюда «проходят оба».

Исправление (§8.8): деструктор двери сначала снимает свои тайлы, а затем отдаёт стену
уцелевшей сценарной двери в той же колонке карты (`FindDoorOnSameColumn()` →
`BuildCollision()`). Порядок удаления не важен, `BuildCollision()` идемпотентна, кадра
«открытой стены» нет: номер уцелевшей двери уже лежит в `m_vDoorHitSet` персонажей рядом с
прошлого тика.

### 13.3. Баг 3: маска проверялась после отправки снапшота

`CBaseEntity::Snap` — единственное место, где вообще спрашивалась `m_Mask`:

```cpp
void CBaseEntity::Snap(int SnappingClient)
{
    if(IsVisibleFor(SnappingClient))
        TriggerEvent(EventSnap, SnappingClient, m_vIDs);
}
```

Наследники рисуют себя **до** вызова базы:

```cpp
// было: CPickupEntity::Snap
if(NetworkClipped(SnappingClient)) return;
GS()->SnapPickup(SnappingClient, GetID(), m_Pos, ...);   // уже нарисовано
CBaseEntity::Snap(SnappingClient);                       // маска спрашивается только здесь
```

Маску мишени выставляли правильно (`CShootmarkerObjective::Setup(..., GetObjectiveOwnerID(),
GetClientsMask())`), но `SnapPickup`/`SnapLaser` уходили всем клиентам в поле зрения — в
одиночном сценарии все видели мишени всех. Маска «работала» только для
`TriggerEvent(EventSnap)`, то есть для скиллов, и это маскировало ошибку.

Решение — одно правило, проверяемое **до** рисования (`base_entity.{h,cpp}`):

```cpp
bool CBaseEntity::IsVisibleFor(int SnappingClient) const
{
    // -1 — снапшот «не для клиента»: область видимости скрывает сущность от игрока, не от него
    if(SnappingClient < 0)
        return true;

    return m_Mask == CmaskAll() || CmaskIsSet(m_Mask, SnappingClient);
}
```

`CPickupEntity::Snap` и `CLaserEntity::Snap` начинаются с
`if(!IsVisibleFor(SnappingClient) || NetworkClipped(SnappingClient)) return;`.

Побочно снят UB: `CmaskIsSet(Mask, -1)` — это `CmaskOne(-1)`, то есть `1 << -1`. База
вызывалась и с `SnappingClient == -1`, а ветка `m_Mask == CmaskAll()` отсекала его не всегда.
`IsVisibleFor` отвечает про -1 явно, до арифметики.

### 13.4. Баг 1, вторая половина: objective считал мобов, которых уже нет

Аннигиляция в `defeat_mobs` завершается, когда `m_SpawnedBotIds` пуст, а список уменьшается
только в `OnCharacterDeath` и только для моба из списка. Если моб исчез без события смерти
(бот выгружен, персонаж снят движком, запись игрока пропала вместе с миром), cid оставался в
списке навсегда: шаг ждал убийство, которого уже нельзя сделать — тот самый «остался 1 моб»,
когда моб вне досягаемости (застрял в закрытой комнате, ушёл в другой мир, был разобран).

```cpp
void PruneVanishedMobs()
{
    std::erase_if(m_SpawnedBotIds, [this](int ClientID)
    {
        const auto* pPlayer = GS()->GetPlayer(ClientID);
        return !pPlayer || !pPlayer->IsBot()
            || static_cast<const CPlayerBot*>(pPlayer)->GetBotType() != TYPE_BOT_MOB;
    });
}
```

Вызывается в начале `OnActiveImpl()`: счётчик следует за миром, а не за списком, который
никто не чистит. Переиспользованный cid (игрок или другой бот) мобом этого шага не считается.

### 13.5. Что нашлось в том же классе

| место | что было | стало |
| --- | --- | --- |
| персональный дроп задачи (`CEntityDropItem`) | дроп одного игрока лежал в общем мире: его видели все, а не-владелец рядом получал ещё и чат `You have … Replace with …` | `SetPersonal()` у сценарного дропа: `IsVisibleForClient` отсекает чужих, `Tick` не шлёт им сообщение; гравипушка и раньше фильтровала через `CanTake` |
| `CEntityObjectDestroy` (`scenarios/entities/dungeon/object_destroy.*`) | сценарная сущность без маски, тикает всех персонажей | ниоткуда не создаётся (мёртвый код); при возврате в blueprint её нужно переписать по общему правилу |

Проверено и оставлено как есть: `CreateHammerHit(pos, mask)`, `CreatePlayerSpawn(pos, mask)`,
`CreateDamage(..., mask)`, `CShootmarkerObjective::TickMarker` (снаряд чужого клиента мишень
не разрушает), `CItemPickupObjective` (дроп на участника), `CEntityDropItem::CanTake`,
`CEntityDungeonWaitingDoor` (маски не было и нет).

### 13.6. Как это проверять при ревью

```bash
# ни одна сценарная дверь не знает про клиентов
grep -rn "m_ClientMask\|SetClientMask" src/game/server/core/scenarios || echo "ok"
# маска спрашивается до рисования, а не после
grep -rn "IsVisibleFor" src/game/server/core/entities/group
# сценарный дроп персонален
grep -rn "SetPersonal" src/game/server/core
# objective не ждёт моба, которого нет
grep -rn "PruneVanishedMobs" src/game/server/core/scenarios
```

Правило в одну строку: **если сценарий создаёт сущность в общем мире, он обязан сказать, кто
её видит (маска на снапшоте) и кого она останавливает (мир, без маски).** Смешать эти два
вопроса в одном поле — и есть источник всех трёх багов.
