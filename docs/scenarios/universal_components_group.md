# Универсальные objective-компоненты: `shootmarkers` и `pick_item_task`

> [Актуальные компоненты и ветвление](blueprints.md). Ниже описана история реализации. Ограничения режимов изменились.

Задача: открыть «мишени со здоровьем» и «собрать предметы» для подземелий и миров,
не сломав старые сценарии. Сделано рефакторингом сценариев, а не заплаткой в общем классе.

- Сервер: `kurosio/Teeworlds-MRPG-0.6` (этот репозиторий) — реализовано в исходниках.
- Редактор: `kurosio/Teeworlds-MRPG-0.6-Web` — разработка ведётся в том репозитории.

Документ — журнал раундов: в §1–§13 имена компонентов те, с которыми раунды делались
(`universal_door_control`, `world_complete`, `quest_condition`…). Текущие имена, правило, по
которому они устроены, и таблица переименований — в §16.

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
    scenario_door.h/.cpp          (новое) CEntityScenarioDoor: дверь сценария на общей CBaseDoor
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
  пропускается (`ComponentRegistry::Create()`). Универсальный компонент работает в любом виде
  сценария (§10), целенаправленный (`dungeon_*`, `world_*`) — только в своём виде, в чужом он
  так же логируется и пропускается (§14).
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

Изменения в редакторе:

1. `editor-studio/editor-core/registry.js` — `scenarioModeSchemas.dungeon.componentTypes`
   и `.world.componentTypes`;
2. `editor-studio/api/ai-schema.php` — те же списки для ИИ/MCP-схемы;
3. `editor-studio/SCENARIO_LOGIC.md` — раздел «Universal objectives in group scenarios».

`editor-studio/api/scenario-files.php` править не нужно: оба типа уже в
`scenario_known_component_types()`. Поля компонентов не менялись.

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

- **вид важнее темы**: `quest_action` и `dynamic_condition` (квест-гейт) лежат в разных файлах,
  потому что один делает, а другой ждёт; `defeat_mobs` лежит с мишенями, потому что заводит
  сущности;
- **`Scenario*Component`** — общий компонент, работает в любом виде сценария
  (в его основе `PlayerAwareComponent`, который спрашивает участников у сценария);
- **имя JSON говорит, где компонент живёт** (§16): без префикса — в любом виде и в любой форме,
  `group_` — только в группе, `dungeon_` — только в подземелье. Имена классов от этого не
  зависят: `ItemConditionComponent`, `ScenarioCompleteComponent`, `ScenarioDoorComponent`;
- **базы** (`base.h`) не регистрируются и не являются компонентами — это только общий код
  для наследников.

| JSON `type` | Заголовок | Класс | База |
| --- | --- | --- | --- |
| `message` | `actions.h` | `ScenarioMessageComponent` | `PlayerAwareComponent` |
| `follow_camera` | `camera.h` | `ScenarioFollowCameraComponent` | `ScenarioCameraComponent` |
| `camera` | `camera.h` | `ScenarioCameraComponent` | `PlayerAwareComponent` |
| `wait` | `conditions.h` | `ScenarioWaitComponent` | `PlayerAwareComponent` |
| `emote` | `actions.h` | `ScenarioEmoteComponent` | `PlayerAwareComponent` |
| `teleport` | `actions.h` | `ScenarioTeleportComponent` | `PlayerAwareComponent` |
| `character_restrictions` | `actions.h` | `ScenarioCharacterRestrictionsComponent` | `PlayerAwareComponent` |
| `restore_resources` | `actions.h` | `ScenarioRestoreResourcesComponent` | `PlayerAwareComponent` |
| `dynamic_condition` | `conditions.h` | `ScenarioDynamicConditionComponent` | `ConditionBranchComponent` |
| `condition_movement` | `conditions.h` | `ScenarioMovementConditionComponent` | `ConditionBranchComponent` |
| `quest_action` | `actions.h` | `ScenarioQuestActionComponent` | `PlayerAwareComponent` |
| `branch_random` | `conditions.h` | `ScenarioBranchRandomComponent` | `PlayerAwareComponent` |
| `use_chat_code` | `conditions.h` | `ScenarioUseChatComponent` | `PlayerAwareComponent` |
| `defeat_mobs` | `objectives.h` | `ScenarioDefeatMobsComponent` | `PlayerAwareComponent` |
| `door_control` | `actions.h` | `ScenarioDoorComponent` | `PlayerAwareComponent` |
| `shootmarkers` | `objectives.h` | `ScenarioShootmarkersComponent` | `PlayerAwareComponent` |
| `pick_item_task` | `objectives.h` | `ScenarioPickItemTaskComponent` | `PlayerAwareComponent` |
| `item_condition` | `conditions.h` | `ItemConditionComponent` | `PlayerAwareComponent` |
| `scenario_complete` | `actions.h` | `ScenarioCompleteComponent` | `PlayerAwareComponent` |
| `group_set_flags` | `actions.h` | `ScenarioGroupFlagsComponent` | `PlayerAwareComponent` |
| `group_set_lives` | `actions.h` | `ScenarioGroupLivesComponent` | `PlayerAwareComponent` |
| `group_set_spawn` | `actions.h` | `ScenarioGroupSpawnComponent` | `PlayerAwareComponent` |
| `activate_point` | `objectives.h` | `ActivatePointComponent` | `PlayerAwareComponent` |
| `dungeon_complete` | `actions.h` | `DungeonCompleteComponent` | `ScenarioCompleteComponent` (пресет) |
| `actor_create` | `actors.h` | `ScenarioActorCreateComponent` | `ScenarioActorComponent` |
| `actor_action` | `actors.h` | `ScenarioActorActionComponent` | `ScenarioActorComponent` |
| `actor_remove` | `actors.h` | `ScenarioActorRemoveComponent` | `ScenarioActorComponent` |

Раскладка раунда 4 дала 26 JSON-имён; после §16 их 23: три имени-пресета (`dungeon_door_control`,
`world_group_lives`, `quest_condition`) стали алиасами одного типа.

Виды и формы каждого типа перечислены в §14: 21 тип создаётся в любом виде, 2 целенаправленных
(`dungeon_activate_point`, `dungeon_complete`) относятся только к подземелью (позже точка
захвата стала универсальной — см. §17).

### 6.1. Что улучшено по ходу раскладки

- **Два новых виртуальных вопроса вместо `dynamic_cast` в компонентах**:
  `ScenarioBase::IsParticipant(ClientID)` (проверка «свой ли игрок» без построения списка)
  и `ScenarioBase::IsGroupScenario()` (нужен для баланса силы мобов). Оба переопределены
  в `PlayerScenarioBase`/`GroupScenarioBase`.
- **Групповые компоненты перестали молчать**: `group_set_*` были на
  `Component<ScenarioBase, ...>` с `dynamic_cast<GroupScenarioBase*>` внутри `OnStartImpl` и
  молча ничего не делали в одиночном сценарии. С §10 состояние (жизни, флаги, точка
  спавна) живёт в `ScenarioBase`, поэтому те же компоненты работают в любом виде сценария.
- **`world_group_lives` больше не копия `group_set_lives`**: тогда это был класс-наследник с
  другим именем, в §16 имя стало алиасом, и копии не осталось вовсе.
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
  `TickSpeed()/5` в `condition_movement`/`activate_point` обёрнуты в
  `std::max(1, ...)`.
- **Broadcast без временного вектора игроков**: `ForEachClientID` вместо
  `Scenario()->GetPlayers()` в `activate_point` и `scenario_complete`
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
# все имена компонентов на месте (33 штуки, вместе с тремя актёрами из §18)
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

### 8.2. Стало: дверь сценария — частный случай двери мира

```cpp
// entities/logic/base_door.h — общая механика всех непроходимых дверей (§8.10)
class CBaseDoor : public CEntity
{
    int m_WallNumber {};                           // номер стены, а не сущности (§8.8)
    virtual bool Blocks(const CCharacter*) const = 0;
    void BuildWall() const;                        // тайлы TILE_STOPA с номером стены
    void Tick() override;                          // стена + SetDoorHit() тем, кого держит
    void Snap(int SnappingClient) override;        // лазер LASERTYPE_DOOR
    ...
};

// entities/scenario_door.h — дверь сценария: только ответ «кого она держит»
class CEntityScenarioDoor final : public CBaseDoor
{
    int64_t m_ClientMask {};                       // участники сценария
    bool Blocks(const CCharacter* pChar) const override;
    bool IsVisibleFor(int SnappingClient) const override;

public:
    CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos, int64_t ClientMask);
    void SetClientMask(int64_t ClientMask);        // состав сценария изменился
};
```

Ключевое свойство: дверь **принадлежит сценарию** — не миру и не строке в маске. `Tick()`
останавливает ровно две категории персонажей:

```cpp
bool CEntityScenarioDoor::Blocks(const CCharacter* pChar) const
{
    const CPlayer* pPlayer = pChar->GetPlayer();
    if(!pPlayer) return false;

    // моб — существо того сценария, который его создал: он не должен уходить из арены
    if(pPlayer->IsBot() && static_cast<const CPlayerBot*>(pPlayer)->GetBotType() == TYPE_BOT_MOB)
        return true;

    // остальные — только участники этого сценария
    return CmaskIsSet(m_ClientMask, pPlayer->GetCID());
}
```

Отсюда главное для игрока: **одиночные сценарии независимы**. Игрок, который бежит свою
цепочку по той же карте, проходит сквозь чужую дверь (он не в её маске), а его собственная
дверь останавливает только его. Никто не ждёт «пока второй выполнит действие».

Маску даёт сценарий через `ScenarioBase::GetClientsMask()`: для одиночного сценария это один
клиент, для подземелья и мира — участники. Состав меняется на ходу, поэтому
`ScenarioBase::Tick()` синхронизирует маску, пока у сценария есть двери.

Мобы блокируются **всегда**, в любом виде сценария: именно их свободный проход через закрытую
дверь подземелья и запускал «остался 1 моб, а objective не завершается» (§8.7).

### 8.3. Кто владеет дверями

Дверь принадлежит сценарию, а не шагу: шаг создаёт её по `key`, следующий шаг удаляет по
тому же `key`. Владение вынесено в `ScenarioDoors` (`base/scenario_doors.{h,cpp}`):

```cpp
class ScenarioDoors
{
public:
    bool Create(CGameWorld* pGameWorld, const std::string& Key, vec2 Position, int64_t ClientMask);
    bool Remove(std::string_view Key);
    bool Has(std::string_view Key) const;
    void Clear();                                  // Stop() сценария
    void SetClientMask(int64_t ClientMask);        // состав изменился: дверь догоняет
    bool IsEmpty() const;                          // дверей нет — маску можно не считать
private:
    std::map<std::string, std::unique_ptr<CEntityScenarioDoor>, std::less<>> m_DoorsByKey;
    int64_t m_ClientMask = 0;
};
```

- карта одна и лежит в `ScenarioBase` (`m_Doors`), поэтому `Player/Group/World`-сценарии
  больше не держат по своей копии;
- `ScenarioBase::CreateDoor/RemoveDoor/HasDoor` — единственный публичный вход, маску
  сценарий подставляет сам;
- в `ScenarioBase::Tick()` перед шагами идёт `m_Doors.SetClientMask(GetClientsMask())`
  (только когда двери вообще есть): игрок вошёл в группу — дверь стала ему видна и солидна,
  вышел — перестала. Учебник проходит ту же строку, просто его маска не меняется, и вызов
  ничего не делает (`SetClientMask` сравнивает маску и выходит);
- `ScenarioBase::Stop()` вызывает `m_Doors.Clear()`: после сценария на карте не остаётся
  ни сущностей, ни тайлов.

### 8.4. Тайлы коллизии убирает сама дверь

Тайлы живут дольше сущности, и после `RemoveDoor` в карте оставался «фантомный» блок, а новая
дверь с переиспользованным snap-id становилась солидной ещё и на старом месте. Поэтому
единственное место, где дверь снимается, — её деструктор, а стену снимает **последняя** дверь
на ней (§8.8):

```cpp
CBaseDoor::~CBaseDoor()
{
    // счётчик дверей стены: пока хоть одна стоит, тайлы остаются
    if(--Wall.m_RefCount > 0)
        return;

    pGS->Collision()->ClearDoorFromToCollisionAt(Wall.m_DeepestPos, m_PosTo, m_WallNumber);
}
```

`m_DeepestPos` — начало самой глубокой двери этой стены: отрезки всех дверей кончаются на одной
стене, поэтому их объединение и есть «от самого глубокого начала до стены». Это важно для двух
дверей одной стены с разной глубиной: пережившая дверь не должна получить «обрезанную» стену.

`CCollision::ClearDoorFromToCollisionAt(From, To, Number)` проходит по ограничивающему
прямоугольнику отрезка и снимает только тайлы с этим `Number`, не трогая чужие двери и стены.
Любой путь удаления (`RemoveDoor`, замена двери по тому же `key`, `Stop()` сценария,
разрушение сценария) проходит через деструктор, поэтому «забыть почистить» нельзя.

### 8.5. Геометрия берётся из карты

Blueprint задаёт только позицию: `position`. Форма двери (вверх до ближайшей стены) — это
свойство карты, а не сценария, и она одинакова у дверей домов и входа в подземелье.
Поэтому сканирование (`FillLengthWall(vec2(0, -1), …)`) зашито в сущность, а поля
`direction`/`length` в JSON не появлялись.

### 8.6. JSON-контракт не изменился

```json
{ "type": "universal_door_control", "key": "door_1_1",
  "position": { "x": 1049, "y": 1009 }, "action": "create" }
{ "type": "universal_door_control", "key": "door_1_1", "action": "remove",
  "next_step_id": "part_1_2" }
```

Ни `owner`, ни `mask`, ни глубины стены в blueprint не появилось: владелец двери — сценарий,
который её создал, а форма берётся из карты. `dungeon_door_control` — пресет того же типа.

### 8.7. Кто именно должен стоять: три попытки и итог

Один и тот же вопрос — «кого останавливает дверь» — решался трижды, и на нём видно, почему
маска нужна, но недостаточна:

| раунд | правило | что сломалось |
| --- | --- | --- |
| 5 | только персонажи в маске участников | моб подземелья — бот-клиент **вне** маски: `SetDoorHit` не вызывался, `m_vDoorHitSet` пуст, моб уходил через закрытую дверь в комнату, куда игроку нельзя, и objective «осталось убить 1 моба» висел вечно |
| 12 | дверь без маски, стена мира для всех | исчезла независимость: второй игрок на той же карте ждал у чужой двери, пока первый выполнит действие — «в одиночном сценарии игрок просто стоит и ждёт» |
| 13 | маска участников **плюс** мобы сценария (`TYPE_BOT_MOB`) | — |

Правило, которое теперь записано в коде: **дверь принадлежит сценарию, а не миру.** Сценарий
решает, кто в нём участвует (маска) и кто в нём живёт (мобы); всё остальное — чужие игроки,
чужие мобы, зрители — проходит мимо. Это же объясняет, почему маска остаётся и в `Snap()`:
чужую дверь не должно быть видно, иначе она выглядит как препятствие, которого нет.

### 8.8. Номер тайла — номер стены, а не номер сущности

Снять маску в раунде 12 было мало ещё и по технической причине: `CCollision` хранит **один
номер двери на тайл**.

```cpp
// collision.cpp
m_pDoor[Index].m_Number = Number;   // SetDoorFromToCollisionAt — перезаписывает номер
```

Пока номер был `GetID()` сущности, две двери на одной стене (у двух игроков дверь одного шага
стоит в одной точке карты) жили по очереди: стена принадлежала той, что записала номер
последней. Пока обе стоят — закрыто (обе помечали всех), но стоило удалить вторую — её
`Clear` снимал тайлы, и у первой двери стены больше нет, хотя сущность стоит и лазер рисуется.
Это и есть отчёт «как будто одна дверь на два сценария, проходят оба».

Поэтому номер теперь принадлежит **стене**:

```cpp
// CBaseDoor: отрезок заканчивается на стене, к которой растёт — этот тайл и есть имя стены
m_WallNumber = WALL_NUMBER_BASE - GS()->Collision()->GetPureMapIndex(m_PosTo);
```

Конструктор один на все двери, поэтому номер стены считается в одном месте, а не в каждой
двери.

- `WALL_NUMBER_BASE = -1000`: snap-id 16-битные, `TEAM_ALL = -2`, `TEAM_SPECTATORS = -1`,
  так что стены сценариев живут в своём отрицательном диапазоне и ни с кем не сталкиваются;
- все двери одной стены пишут **один и тот же** номер — перезаписи больше нет;
- «кого останавливает» решается персонально: `SetDoorHit(m_WallNumber)` получает только тот,
  кого дверь блокирует (§8.2). Две независимые двери на одной стене работают одновременно;
- удаление: у каждой стены в `CBaseDoor` есть счётчик (`s_Walls`), дверь снимает тайлы только
  когда уходит последняя, поэтому порядок удаления не важен и кадра «открытой стены» нет —
  номер уцелевшей двери уже лежит в `m_vDoorHitSet` персонажей рядом с прошлого тика;
- отрезки двух дверей одной колонки не пересекаются: `FillLengthWall` кончается на первой
  стене, поэтому «своя» стена у каждой двери своя, а общая — только у дверей одной стены.

Поверх этого `Tick()` раз в тик проверяет головной тайл стены (`GetDoorTile`): если тайлы
пусты, дверь записывает стену заново (тайл, занятый чужой стеной, не отбирается — две разные
стены могут пересечься в одном тайле). Это дешёвая страховка правила «нарисованная дверь всегда
солидна» — один `GetPureMapIndex` + `GetDoorTile` на дверь за тик.

### 8.9. Что проверить

```bash
# дверь не знает ни одного чужого клиента: только маска сценария и мобы
grep -n "Blocks" -A 8 src/game/server/core/scenarios/entities/scenario_door.cpp

# номер стены, а не сущности
grep -rn "WallNumber\|WALL_NUMBER_BASE" src/game/server/core/scenarios

# тайлы снимает последняя дверь стены, счётчик живёт в базовой двери
grep -rn "s_Walls\|ClearDoorFromToCollisionAt" src/game/server/core/entities/logic/base_door.cpp

# все двери мира — наследники одной базовой двери
grep -rn "public CBaseDoor" src/

# маска синхронизируется, пока есть двери
grep -rn "m_Doors.SetClientMask" src/game/server/core/scenarios
```

### 8.10. Одна дверь мира для всех, кто не пропускает

Механика двери не принадлежит сценарию: в игре шесть сущностей пишут одни и те же тайлы
`TILE_STOPA` и отличаются только ответом «кого я держу». Поэтому вся техника собрана в
`core/entities/logic/base_door.{h,cpp}` (`CBaseDoor`), а каждая дверь — наследник, который
отвечает на один вопрос:

| дверь | тип сущности | кого держит (`Blocks`) | лазер (`DrawLaser`) |
| --- | --- | --- | --- |
| `CEntityScenarioDoor` | `ENTTYPE_DEFAULT_DOOR` | участники маски + мобы | всегда (только для своей маски) |
| `CEntityHouseDoor` | `ENTTYPE_DEFAULT_DOOR` | все, кроме владельца/его эйдолона или гильдии-владельца | пока закрыта |
| `CBotWall` | `ENTTYPE_BOT_DOOR` | боты по флагам (гард-неписи проходят) | пока кого-то держит |
| `CLogicWallWall` | `ENTTYPE_TOOLS` | всех, пока стена цела | пока цела |
| `CLogicDoorKey` | `ENTTYPE_LASER` | всех, у кого нет предмета | всегда |
| `CEntityDungeonWaitingDoor` | `ENTTYPE_DUNGEON_DOOR` | всех, пока комната ожидания закрыта | пока закрыта |

Что даёт общая база:

- **один цикл пометки** вместо шести копий: `CBaseDoor::Tick()` идёт по персонажам,
  спрашивает `Blocks()` и ставит `SetDoorHit(m_WallNumber)` — то же, что делает `CDoor` в
  Teeworlds 0.7/DDNet через `GetMoveRestrictions(callback, pUser)`;
- **номер стены вместо snap-id**: раньше каждая дверь, кроме сценарной, писала `GetID()`, и две
  двери на одной стене затирали номер друг друга (тот же баг, что в §8.8, но для домов и
  логических стен);
- **счётчик стен**: последняя ушедшая дверь снимает тайлы, раньше логические стены и боты-стены
  не снимали их никогда, а дверь дома — тоже;
- **одна страховка** «нарисованная дверь солидна» и одно место, где рисуется лазер
  (`LASERTYPE_DOOR`).

Правило для новой двери: если она не пропускает персонажей, она наследует `CBaseDoor` и
переопределяет `Blocks()` — больше ничего. Свои тайлы (`SetDoorCollisionAt` напрямую) писать
нельзя: иначе номер стены снова начнёт перезаписываться.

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

> С раунда 13 это верно для универсальных компонентов: целенаправленные имена (`dungeon_*`,
> `world_*`) относятся к своему виду и в чужом не создаются — см. §14.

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
- `activate_point` — тот же код, что и раньше, теперь честно работает в любом виде.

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
| двери | маска участников считается только когда двери есть (`GetCount() > 0`), см. §8.3 |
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
`activate_point` отличаются только предикатом и текстом, а не каркасом. Проверки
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
- `ScenarioBase::Tick()` не считает маску участников, если у сценария нет дверей
  (`m_Doors.IsEmpty()`), — самый частый случай;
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

### 13.2. Баги 1 и 2: кого останавливает дверь

Дверь подземелья помечала только тех персонажей, у которых есть `CPlayer` и чей cid входит в
`m_ClientMask`:

```cpp
// было в раунде 5
const CPlayer* pPlayer = pChar->GetPlayer();
if(!pPlayer || !CmaskIsSet(m_ClientMask, pPlayer->GetCID()))
    continue;
```

Моб подземелья — это бот-клиент (`GS()->CreateBot(TYPE_BOT_MOB, ...)`), а `GetClientsMask()`
строится по участникам сценария (§11), то есть **без** мобов. Условие ложно → `SetDoorHit` не
вызывается → `m_vDoorHitSet` пуст → `ApplyMoveRestrictions` пропускает моба сквозь `TILE_STOPA`
двери, в комнату, куда игроку нельзя, и objective «осталось убить 1 моба» висит вечно.

Второй отчёт («второй игрок проходит сквозь дверь, как будто она одна на два сценария») был
про то же место с другой стороны, и он же показал, что простого ответа «дверь — стена мира»
недостаточно: в раунде 12 маску убрали совсем, и тогда игрок в своём одиночном сценарии стал
ждать у чужой двери, пока второй выполнит действие. Итог (§8.2, §8.7):

- **маска осталась** — но только как «участники этого сценария»;
- **мобы блокируются всегда** — они существа сценария, а не посторонние;
- **игрок из другого сценария проходит** — одиночные сценарии независимы, ждать некому.

Техническая половина этого бага — номер тайла, а не маска (§8.8): две двери на одной стене
перезаписывали номер друг друга, и удаление второй открывало стену для первой. Номер теперь
принадлежит стене (`m_WallNumber`), а блокировка решается персонально через `SetDoorHit()`,
поэтому две независимые двери на одной стене работают одновременно, а счётчик стен в
`CBaseDoor` снимает тайлы только вместе с последней дверью.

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
# дверь останавливает только своих: участников и мобов сценария
grep -n "Blocks" -A 8 src/game/server/core/scenarios/entities/scenario_door.cpp
# номер тайла принадлежит стене, а не сущности
grep -rn "WallNumber\|WALL_NUMBER_BASE" src/game/server/core/scenarios
# маска спрашивается до рисования, а не после
grep -rn "IsVisibleFor" src/game/server/core/entities/group
# сценарный дроп персонален
grep -rn "SetPersonal" src/game/server/core
# objective не ждёт моба, которого нет
grep -rn "PruneVanishedMobs" src/game/server/core/scenarios
```

Правило в одну строку: **сценарная сущность обязана ответить на два вопроса по отдельности —
кто её видит (маска на снапшоте) и кого она останавливает (маска участников плюс существа
сценария).** Ответ «все» неверен дважды: он ломает независимость одиночных сценариев, а ответ
«никто», наоборот, выпускает моба из закрытой комнаты.

## 14. Раунд 13: целенаправленные компоненты остаются целенаправленными

В §10 вид сценария перестал быть частью типа компонента — и это верно для поведения: участники,
двери, жизни, завершение спрашиваются у `ScenarioBase`. Но вместе с видом из типов ушла и
**доступность**: `dungeon_complete` создавался в туториале, `world_complete` — в подземелье.
Редактор такие типы в чужом режиме никогда не предлагал (у него свои списки на
`universal`/`dungeon`/`world`), а сервер принимал любую запись.

Теперь правило выражено в коде, а не в голове автора blueprint-а:

- **вид прогона** — `ScenarioBase::GetSceneKind()`: его отвечает конкретный класс сценария
  (`CUniversalScenario` → `SCENEKIND_UNIVERSAL`, `CDungeonScenario` → `SCENEKIND_DUNGEON`,
  `CWorldScenario` → `SCENEKIND_WORLD`; у `CEidolonScenario` шагов нет, поэтому там
  универсальный вид);
- **доступность** — `IStepComponent::SceneKinds`, по умолчанию `SCENEKIND_ALL`: универсальный
  компонент ничего не объявляет и создаётся везде;
- **единственный вход** — `ComponentRegistry::Create()` создаёт компонент только когда
  `SceneKinds & GetSceneKind()`, иначе пишет в лог и пропускает запись — ровно как для
  неизвестного типа. Сервер не падает, шаг работает без этой записи.

| JSON `type` | вид | почему |
| --- | --- | --- |
| `activate_point` | любой вид (было: dungeon) | точка захвата; форма любая, `entire_group` решает |
| `dungeon_complete` | dungeon | Dungeon Finish: финиш подземелья без звука и наград |
| остальные 21 | все три вида | работают через участников сценария (§10, §11) |

`scenario_complete` — не мировой тип, несмотря на прежнее имя `world_complete`: это завершение
сценария со звуком и наградами для любого вида, поэтому оно доступно везде. Свой финиш у
подземелья — `dungeon_complete`; он наследует `scenario_complete`, поэтому вид объявляет заново
(`SceneKinds = SCENEKIND_DUNGEON`) — наследник не наследует чужую целенаправленность.

Второе измерение — **вид участников** (`SceneForms`): `SCENARIOFORM_SINGLE` (один игрок) и
`SCENARIOFORM_GROUP` (группа). Групповыми объявлены `group_set_flags`, `group_set_lives`,
`group_set_spawn` и целенаправленные типы подземелья: состояние группы не ставится в сценарии
одного игрока. Всё остальное работает в обеих формах.

| форма | типы |
| --- | --- |
| одиночный и групповой (`SCENARIOFORM_ANY`) | 18 типов: действия, условия, цели, `scenario_complete` |
| только групповой (`SCENARIOFORM_GROUP`) | `group_set_flags`, `group_set_lives`, `group_set_spawn`; точка захвата и завершение подземелья — по виду, см. §17 |

Проверка в реестре одна на оба измерения: `SceneKinds & GetSceneKind()` и
`SceneForms & (IsGroupScenario() ? GROUP : SINGLE)`; чужая запись пишется в лог и пропускается.

Совместимость проверена по данным: двери (`door_control`, прежнее имя `dungeon_door_control`)
встречаются только в dungeon-blueprint-ах (16 записей), `dungeon_complete` — только там же (2),
`scenario_complete` — в world (3) и остаётся доступным везде; групповые
(`group_set_flags/lives/spawn`) — в одном подземелье и двух мировых событиях, то есть ровно там,
где они и работают; `activate_point` в текущих данных не встречается.

Проверка при ревью:

```bash
# вид прогона отвечает только класс сценария
grep -rn "GetSceneKind" src/game/server/core/scenarios
# целенаправленные типы объявляют свой вид
grep -rn "SceneKinds = SCENEKIND_" src/game/server/core/scenarios/impl/components
# реестр — единственное место создания компонентов
grep -rn "ComponentRegistry::GetInstance().Create" src/game
```

## 15. Раунд 14: один переключатель «любой / все участники»

Проверки участников в группе делали это по-разному: `condition_movement` и
`activate_point` спрашивали `entire_group`, `item_condition` всегда требовал
всех, у `dynamic_condition` для предметов был свой третий переключатель (`item_scope:
all_players`), а `use_chat_code` завершался на первом написавшем. Один и тот же вопрос — «кто
именно должен пройти» — имел три разных ответа в трёх компонентах.

Теперь ответ один, и он читается в одном месте — `PlayerAwareComponent::MatchesParticipants()`:
`entire_group: false` — достаточно одного участника, `true` — нужны все. Всё остальное решается
этим полем.

| компонент | что проверяет | `entire_group` без поля в blueprint-е |
| --- | --- | --- |
| `dynamic_condition` (`item_count`) | у кого есть предмет | `false` (как было); старый `item_scope: all_players` = `true` |
| `dynamic_condition` (`quest_state`; сюда же ведёт старое имя `quest_condition`) | у кого квест в нужном состоянии | `false` |
| `condition_movement` | кто стоит в зоне | `false` (и радиус зоны 128 / 256) |
| `activate_point` | кто держит точку | `false` |
| `item_condition` | у кого есть предмет | `true` — этот тип и раньше требовал всех |
| `pick_item_task` | кто забрал свой дроп | `true` — как раньше, дроп персональный |
| `use_chat_code` | кто написал код | `false` — как раньше, достаточно первого |

Два следствия для тех, кто пишет blueprint:

- **старые файлы не меняют поведения**: у двух компонентов, которые раньше всегда требовали
  всех, `entire_group` по умолчанию `true`, поэтому отсутствие поля сохраняет прежний смысл, а
  выбор появляется только когда автор его напишет;
- **`item_scope` больше не второй переключатель**: у `dynamic_condition` остались `any_player`
  (по умолчанию) и `total` (сумма по группе), а `all_players` принимается ради старых
  blueprint-ов и означает «на каждого игрока, но для всей группы» (`entire_group: true`).

Действия (`message`, `emote`, `follow_camera`, `teleport`, `character_restrictions`,
`restore_resources`) переключателя не имеют по смыслу: они применяются ко всем участникам.
Единственное исключение — `teleport` ждёт, пока у всех участников появится персонаж, иначе
группа разделилась бы; это не «любой/все», а готовность группы.

Проверка при ревью:

```bash
# переключатель спрашивается в одном месте
grep -rn "MatchesParticipants" src/game/server/core/scenarios/impl/components | wc -l
# ручных Any/All по участникам в компонентах не осталось
grep -rn "Participants.All(\|Participants.Any(" src/game/server/core/scenarios/impl/components
```

## 16. Раунд 15: имя компонента говорит, где он живёт

Имена складывались исторически: `universal_door_control` и `dungeon_door_control` были одной
дверью, `world_complete` — завершением сценария любого вида, `set_group_lives` — групповыми
жизнями, а `world_group_lives` — их же копией под мировым именем. По имени нельзя было понять ни
где компонент работает, ни почему таких имён два.

Правило теперь одно и оно читается в самом имени: **префикс — это область существования**.

| префикс | где создаётся | типы |
| --- | --- | --- |
| нет | любой вид, любая форма | `message`, `emote`, `follow_camera`, `teleport`, `character_restrictions`, `restore_resources`, `quest_action`, `door_control`, `scenario_complete`, `wait`, `dynamic_condition`, `condition_movement`, `branch_random`, `use_chat_code`, `item_condition`, `shootmarkers`, `pick_item_task`, `defeat_mobs` |
| `group_` | только групповой сценарий | `group_set_flags`, `group_set_lives`, `group_set_spawn` |
| `dungeon_` | только подземелье | `dungeon_complete` (точка захвата стала `activate_point`, §17) |

`world_` остался свободен: мировых типов не осталось — `world_group_lives` оказался групповым
состоянием, а `world_complete` — обычным завершением.

### 16.1. Переименования

| было | стало | почему |
| --- | --- | --- |
| `universal_door_control` | `door_control` | дверь работает в любом виде, префикс не нужен |
| `dungeon_door_control` | `door_control` | та же дверь: один тип, а не два |
| `universal_condition_item` | `item_condition` | универсальная проверка предметов |
| `universal_pick_item_task` | `pick_item_task` | цель работает и на одного, и на группу |
| `universal_shootmarkers` | `shootmarkers` | то же |
| `world_complete` | `scenario_complete` | завершение любого сценария со звуком и наградами |
| `set_group_flags` | `group_set_flags` | префикс первым: сразу видно форму |
| `set_group_lives` | `group_set_lives` | то же |
| `set_group_spawn` | `group_set_spawn` | то же |
| `world_group_lives` | `group_set_lives` | те же жизни группы, мирового поведения не было |
| `quest_condition` | `dynamic_condition` | пресет квест-гейта; поля `condition_type: quest_state`, `step: -1`, `show_progress: false` |

Три последних столбца — не только переименование: `dungeon_door_control`, `world_group_lives` и
`quest_condition` были отдельными классами-пресетами (копия поведения под другим именем). Теперь
класс один, а старое имя живёт строкой в таблице алиасов.

### 16.2. Как старые файлы остаются рабочими

`ComponentRegistry::Aliases()` — одна таблица «старое имя → текущий тип» (+ поля, которые старое
имя подразумевало). `ComponentRegistry::Create()` разворачивает имя до поиска фабрики, пишет в лог
одну строку и создаёт текущий тип:

```
scenario: component type 'dungeon_door_control' is the old name of 'door_control'
```

Поэтому `mrpg_shared.sql`, `server_data/tutorial_data.json` и базы игроков продолжают грузиться без
миграции, а новый blueprint пишется уже новыми именами. Данные в репозитории переведены на новые
имена (`mrpg_shared.sql`: 16 дверей, 3 завершения, 10 групповых; `tutorial_data.json`: 18 дверей,
2 проверки предметов, 2 цели, 2 мишени, 1 квест-гейт), но алиасы остаются: они и есть контракт
совместимости.

Классы при этом названы без оглядки на префикс — по смыслу: `ScenarioDoorComponent`,
`ScenarioCompleteComponent` (+ `DungeonCompleteComponent`), `ItemConditionComponent`,
`ScenarioGroupLivesComponent`.

### 16.3. Проверка при ревью

```bash
# имена: 18 без префикса, 3 group_, 2 dungeon_, ни одного universal_/world_/set_group_
grep -rh "static constexpr std::string_view Name = " src/game/server/core/scenarios/impl/components/*.h | sort

# алиасы покрывают все имена, которые встречаются в данных, но не зарегистрированы
grep -n "Aliases()" -A 16 src/game/server/core/scenarios/base/component_registry.h

# старых имён в коде больше нет (только в таблице алиасов и в комментариях)
grep -rn "universal_door_control\|universal_condition_item\|universal_shootmarkers\|universal_pick_item_task\|world_complete\|world_group_lives\|set_group_" src/ | grep -v Aliases
```

## 17. Раунд 20: стабильность, прогресс группы и проверка при сохранении

Раунд 19 закрыл имена и формы. Этот — про то, что происходит с компонентом, когда сценарий
содержит то, чего сервер не ждёт, и про прогресс цели, который видит каждый участник.

### 17.1. Завершённый компонент не работает второй раз

`StepComponent::OnActive()` сначала уменьшал `execution_time`, потом проверял `IsFinished()`.
`IsFinished()` — это «работа сделана **и** время вышло», поэтому компонент с `execution_time`
после своей работы оставался «незавершённым» и получал `OnActiveImpl()` каждый тик до конца
задержки: сообщение уходило повторно, `Finish()` срабатывал второй раз. Теперь проверка стоит на
флаге работы (`m_Finished`), а `execution_time` только держит шаг открытым:

```cpp
if(m_Finished)
    return;
OnActiveImpl();
```

### 17.2. Битый blueprint не роняет сервер

`ScenarioStep::Setup()` создаёт компонент без `try`: конструктор читает JSON (`j.value(...)`,
`j.get_to(...)`) и на неверном типе поля бросает исключение — то есть одна кривая строка в БД
убивала серверу тик. Теперь исключение ловится в одном месте, в `ComponentRegistry::Create()`:
неверный компонент пишется в лог и пропускается, как и неизвестный тип.

```cpp
catch(const std::exception& e)
{
    dbg_msg("scenario", "component type '%s' has invalid fields and is skipped: %s", ...);
    return nullptr;
}
```

Тот же принцип уже работал для `ScenarioData` предметов (`mystd::json::parse` ловит
`parse_error`), поэтому предмет-сценарий с именем вместо JSON («EIDOL Box») грузится, пишет одну
строку в лог и остаётся предметом.

### 17.3. Мишени: прогресс один на всех

`shootmarkers` создавал мишени на весь сценарий (маска — все участники), но не показывал счёт:
`GetTotal()` не вызывался, попадания не считались, и группа видела только «Shoot the targets!».
Теперь цель отдаёт `GetTotal()`, `GetRemaining()`, `GetTotalHits()` и `GetHits()`, а компонент
пишет одну строку на всех:

```
Objective: shoot the targets. Targets: 2/5 | Hits: 8/15
```

Что из этого следует:

- здоровье мишени живёт в её entity group, поэтому попадание любого участника видно всем;
- счётчики читаются из мишеней, а не из состояния игрока: поздно подключившийся участник видит
  текущие числа на следующем обновлении (маска обновляется в `OnActiveImpl`);
- снаряд, который уже забрал мишень, не засчитывается второй раз (`IsMarkedForDestroy`), так что
  одно попадание — один хит;
- чужая пуля мишень не трогает: сначала проверяется владелец снаряда (`OwnerCID` в диапазоне
  игроков), и только потом бит маски. Раньше CID сразу уходил в `CmaskIsSet`, то есть в сдвиг
  `(int64_t)1 << ClientID`: снаряд мира (владельца нет) или снаряд игрока, которого уже нет,
  сдвигал маску на отрицательную величину — это UB, а не «мимо»;
- мишень, получившая последний хит, уничтожается в том же тике (`DestroyMarker` + `break`), а не
  на следующем: раньше она ещё один тик жила с нулевым здоровьем, и остальные снаряды того же
  тика успевали «попасть» в уже мёртвую цель и сдвинуть счётчики;
- та же защита стоит в самой `CmaskOne()` (`gamecontext.h`): CID вне диапазона клиентов выбирает
  никого, а не сдвигает маску; это закрывает весь класс таких вызовов (снапшоты для
  `SnappingClient == -1`, мировые сущности, боты).

### 17.4. Точка захвата стала универсальной

`dungeon_activate_point` использовал только участников запуска (`ScenarioParticipants`), то есть
работал и на одного игрока, и на группу — префикс `dungeon_` был неправдой. Тип переименован в
`activate_point` (вид — любой, форма — любая, `entire_group` решает, кто держит точку),
`dungeon_activate_point` остался алиасом. Заодно исправлен прогресс: `translate_to_percent`
получал `(m_TargetTick, Server()->Tick())`, то есть «сколько прошло от начала сервера», и полоса
никогда не была честной. Теперь считается от начала захвата:

```cpp
translate_to_percent(m_TargetTick - m_ActivationTick, Server()->Tick() - m_ActivationTick)
```

### 17.5. Редактор не даёт сохранить то, что сервер выбросит

Палитра режима фильтровала только меню добавления: загруженный файл с компонентом чужого вида
показывал предупреждение, но сохранялся как есть. Теперь то же правило работает на трёх шагах:
загрузка (предупреждение), смена режима (предупреждение с типом и количеством), сохранение
(отказ с перечислением `тип ×N`). Ключ двери при `action: remove` выбирается из ключей, которые
сценарий сам создаёт (`collectAllDoorKeys`), а не набирается руками.

### 17.6. Проверка при ревью

```bash
# завершённый компонент не перезапускается
grep -n "m_Finished" -A 3 src/game/server/core/scenarios/base/component.h | head

# создание компонента не может бросить исключение наружу
grep -n "catch(const std::exception" -B 3 src/game/server/core/scenarios/base/component_registry.h

# точка захвата: одно имя, бар от начала захвата
grep -rn "activate_point" src/game/server/core/scenarios/ | head

# мишени: четыре счётчика и строка прогресса
grep -n "GetTotalHits\|GetHits\|Objective: shoot the targets" -r src/game/server/core/scenarios/
```
### 17.7. Навигация: «остановить сценарий» и поля, которые ничего не делают

Сервер завершает сценарий по своему маркеру `::end` (`END_SCENARIO_STEP_ID` в `src/base/types.h`):
`ApplyNextStep()` проверяет его раньше поиска шага. Редактор об этом не знал: в списке переходов
такого варианта не было, граф считал ссылку на `::end` битой, а PHP-валидация отвечала
`broken_step_link`, поэтому сохранённый переход молча терялся при редактировании компонента.
Теперь `::end` — обычное значение поля перехода («Stop scenario»), а битой ссылкой не считается
ни в графе, ни в PHP.

Заодно убраны поля, которые сервер для этих компонентов не читает: у гейтов
(`condition_movement`, `dynamic_condition`, `use_chat_code`, `item_condition`, `branch_random`)
переход задаётся своими `pass/fail/true/false_step_id` и перекрывает `next_step_id`, а
`scenario_complete`/`dungeon_complete` завершают сценарий через `CompleteScenario()`. Форма
больше не предлагает там «Go to step», иначе пользователь настраивал бы то, что не работает.

## 18. Актёры сценария

Актёр — бот из БД (`bot_id`), которого сценарий создаёт по тегу. Он годится и для катсцены
(камера, путь, реплики), и для фона: роль (стоит, патрулирует, сопровождает группу) плюс бой
по желанию. Контракт JSON
описан в `blueprints.md` («Актёры»), здесь — устройство.

### 18.1. Кто чем владеет

- `ScenarioActors` (`base/scenario_actors.{h,cpp}`) — реестр актёров одного сценария по
  тегу, по образцу `ScenarioDoors`. `ScenarioBase::m_Actors` очищается в `Stop()` рядом с
  дверями и получает маску участников каждый тик (`SetClientMask`) — актёр видят только
  участники, в том числе пока шаги стоят на паузе. Удалять актёра не обязательно: `Stop()`
  вызывается при любом завершении, деструктор сценария — страховка.
- `ScenarioActorState` — то, что сценарий говорит боту: дом (точка спавна и возврата),
  маска, сценарный путь `m_Move`, взгляд `m_LookAt`, роль `m_Behavior` (режим + `m_Fight`)
  и её ход, враги бойца, читатель диалога `m_TalkingTo`, сила, строки диалога. И сценарий, и бот держат его через `shared_ptr`, поэтому
  бот, который переживёт сценарий на тик, не читает освобождённую память. Слот бота может
  занять другой бот: реестр сверяет не только номер клиента, но и указатель на состояние.
- `ActorRef` — цель: точка, актёр по тегу, ближайший участник или группа (участник, ближайший
  к середине всех живых участников: реальный tee на полу, одинаковый для всех актёров).
  `ScenarioBase::SyncActors()` каждый тик (только когда актёры есть) переводит их в номер
  клиента, раздаёт бойцам врагов — мобов сценария из `m_TaggedMobs` (группу `fight_tag` или
  все) — и находит участника, читающего диалог молотом этого актёра
  (`CPlayerDialog::IsTalkingTo`, окна сценария не в счёт). Бот читает только номера и точки и
  ничего не знает о сценарии.
- `TYPE_BOT_ACTOR = 7` (`mmo_context.h`) и `CActorAI` (`entities/ai_core/actor_ai.*`).
  `CanDamage` всегда `false`, призрачные флаги каждый тик (крюк, столкновения, удар молотом
  самого актёра; урон — у всех, кроме бойца: его попадания должны засчитываться), флаги
  `COLLISION_DISABLED | HOOK_HIT_DISABLED` в DDNet-снапшоте для предсказания клиента. Шагом
  идёт через тюнинг `ETuneZone::WALKING`, как NPC; бегом — с обычным тюнингом.
- Ветки `TYPE_BOT_ACTOR` в `playerbot.cpp`: спавн один раз (без респауна), точка спавна из
  состояния, `IsActiveForClient` — только маска участников, мир — мир сценария, путь — тот же
  поиск пути, что у квестовых мобов, настроение `Friendly`, пустой статус, атрибуты бойца —
  `CalculateAttribute(ID, m_Power)`, как у моба той же силы. Деструктор бота не сбрасывает
  `m_aActiveByQuest` чужого `bot_id`: актёр часто берёт внешность NPC.
- `CPlayerBot::GetEquippedSlotItemID` отдаёт актёру базовый молот (`itHammer`), если у бота БД
  его нет: `FireHammer()` требует предмет, и боец без оружия иначе не смог бы бить.
- `CMobAI::CanDamage` принимает урон от актёра (стреляет только боец). Мобы актёра не
  выбирают целью: у него `m_DisabledBotDamage`, а `IsAllowedPVP` упирается в `CanDamage`.

### 18.2. Удаление без смерти

`CPlayerBot::Vanish()` удаляет персонажа напрямую (эффект исчезновения только участникам) и
помечает игрока на удаление. `KillCharacter()`/`Die()` не используются: они дали бы сообщение
об убийстве, событие `CharacterDeath` для триггеров и респаун.

### 18.3. Движение, бой и роль

`CActorAI::Process()` каждый тик:

1. Сценарный путь (`actor_action move_to`) важнее всего. Новый путь (новый `m_Serial`)
   сбрасывает старый маршрут. Приход в точку — `IsAt()`: 24 px по горизонтали и 64 px по
   вертикали (точку на карте редко ставят точно на пол); к актёру или игроку — `IsNear()` на
   `distance`. Движущаяся цель догоняется сама: поиск пути перезапрашивается, как только
   готов прошлый ответ. На последних 96 px актёр рулит прямо в точку, чтобы остановиться на
   ней. По сроку `m_DeadlineTick` бот сам ставит себя к цели (`PlaceAt()` — эффекты только
   участникам), поэтому и фоновый путь (`wait: false`) не застревает навсегда.
2. С `m_Fight` — бой: держит текущего врага (пока он в списке и не дальше 1.5 радиуса), иначе
   берёт ближайшего в `radius`, бежит к нему (новый враг сбрасывает путь роли) и бьёт оружием
   своего бота.
3. Читатель диалога молотом держит роль: актёр стоит лицом к нему (иначе окно закрылось бы,
   как только патрульный или сопровождающий отошёл).
4. Роль: `idle` стоит (боец без врагов возвращается на пост — `m_SpawnPos`, последнюю точку,
   куда его привели или поставили); `patrol` идёт к точке, ждёт `wait`, берёт следующую по
   `NextPatrolIndex()` (по кругу или туда-обратно); `follow` идёт к цели, пока дальше
   `distance`, стоит, пока не дальше `distance + 32` (без дрожи), а дальше `catch_up` —
   `PlaceAt()` рядом с целью.
5. Стоя смотрит на `m_LookAt` — точку или живую цель.

Путь роли сбрасывается, только когда цель прыгнула дальше 256 px (следующая точка патруля,
телепорт группы): идущей цели `HandlePathFinder` и так пересчитывает путь каждые 5 тиков, а
сброс на каждые 64 px давал рывки у сопровождающего.

Роль держится, пока её не заменят (`SetBehavior` сбрасывает ход патруля и врагов); сценарный путь
её не трогает. Компонент `move_to` ждёт только свой путь (`IsMoving(Serial)`): путь, начатый другим
компонентом, заканчивает ожидание. Если компонент закончился раньше (таймаут шага, ветка),
`OnEndImpl` снимает свой путь, но не чужой и не фоновый.

### 18.4. Диалоги

`CPlayerDialog` получил собственные строки (`m_pLines`) вместо таблиц NPC/квестовых ботов:

- удар молотом идёт обычным путём `StartConversation()` → `Start()`; для актёра `Start()` берёт
  `CPlayerBot::GetActorDialog()`, `IsConversational()` у `CActorAI` — есть ли строки;
- `StartScripted()` открывает окно действия `dialog` и помечает его `m_Scripted`: `Tick()` не
  закрывает такое окно по расстоянию;
- `IsShowing(pLines)` — открыто ли ещё именно это окно; компонент ждёт, пока оно закроется у
  всех читателей, а игроков, вышедших из сценария, перестаёт ждать;
- реплика другого актёра (`tag`) идёт с `left_speaker_id` = его `bot_id`: окно показывает его
  лицо и имя;
- строки — `shared_ptr<const vector<CDialogStep>>`: окно, открытое у игрока, переживает замену
  или удаление актёра; `GetCurrent()` теперь возвращает `const CDialogStep*`.

### 18.5. Чат и разговор

`say` и строки `talk` шлют `CNetMsg_Sv_Chat` от номера бота каждому участнику.
`SendPackMsgTranslate` сам переводит номер в слот клиента, а если у клиента нет слота для актёра
(тот далеко), пишет «Имя: текст» от служебного слота — имя берётся из `ClientName()`, которое
`InitClientBot` выставил по `bot_id`. `talk` говорит строку каждые `interval` секунд;
говорящий и ближайший в разговоре другой собеседник получают `m_LookAt` друг на друга (если
не идут), камера с `follow_camera` следует за говорящим.

### 18.6. Проверка при ревью

```bash
# все ветки нового типа бота
grep -rn "TYPE_BOT_ACTOR" src/game/server
# актёр не умирает при удалении
grep -n "void CPlayerBot::Vanish" -A12 src/game/server/playerbot.cpp
# окно сценария не закрывается по расстоянию
grep -n "m_Scripted" src/game/server/core/components/bots/dialogs_data.cpp
# цели и враги актёров
grep -n "void ScenarioBase::SyncActors" -A50 src/game/server/core/scenarios/base/scenario_base.cpp
# юнит-тесты: приход, встреча, номера путей, патруль, поведения
g++ -std=c++20 -Isrc -I<build>/src src/test/scenario_actors.cpp -lgtest -lgtest_main -pthread && ./a.out
```

## 19. Группа в процентах, честные атаки мобов и чистка

### 19.1. Политика группы: процент и кламп к ростеру

`group_policy` (`resolve_after`, `min_participants`, `min_ratio`) работает только в
групповых сценариях. После `resolve_after` секунд для ворот с `entire_group: true`
требуется `max(min_participants, ceil(ростер × min_ratio))` живых прошедших, но
требование зажато размером ростера: сценарий на троих, начатый двумя, требует двух,
а не недостижимых трёх. `min_ratio` больше 1 и до 100 читается как процент (`50` = `0.5`).
Вышедший участник уходит из ростера, поэтому знаменатель считается по текущим
участникам; до `resolve_after` ворота по-прежнему требуют всех.

### 19.2. `mob_attack`: без пустых ударов, freeze только в раунде

- Раунд от моба не создаётся, если живой участник не в досягаемости фигуры
  (или явного `trigger_range`): нет «удара в воздух» маленьким радиусом вокруг
  моба, когда рядом никого нет. Пропущенный раунд не считается в `strikes`
  и повторяется через `interval`.
- Freeze (направленные формы автоматически, прочие по `freeze`) держится только
  на время телеграфа и удара и снимается в кулдауне: моб между раундами
  сражается обычным AI, а не стоит неподвижно и получает урон.
- Позиция при freeze фиксируется каждый тик в сущностной и ядерной позиции
  (`CCharacter::PinPosition`), а `m_PositionPinned` в ядре дополнительно сжимает
  позицию после `Move()` и обнуляет гравитацию: раньше `SetPos` менял только
  сущностную позицию, ядро продолжало падать под гравитацией, и моб медленно
  уезжал вниз. Это жёсткий freeze моба; мягкий freeze игрока
  (`character_restrictions`) гравитацию не трогает — игрок падает на землю.
- Новые форма `ring` (`inner_radius`..`radius`, центр безопасен) и эффект `blast`
  (взрывы по периметру фигуры через `CreateCircleExplosion`).
- Мобы, появившиеся после старта компонента, регистрируются лениво и так же
  пинятся/освобождаются и возвращают исходные щит и движение в конце.

### 19.3. Broadcast без обрезки слева и снизу

`FormatBroadcastBasicStats` не дополняет append-текст до 200 символов
(`%-200s`): слишком широкая строка может выйти за границы экрана. Текст цели
переносится по словам на строки до 72 Unicode-символов (разрывы только по
пробелу или между целыми UTF-8 последовательностями).

Вертикальное заполнение рассчитывается после переноса и учитывает переводы строк
как в статистике, так и в append-сообщении. Поэтому двухстрочная или более длинная
цель забирает соответствующее число пустых строк из нижнего отступа, а её последние
строки не вытесняются за нижнюю границу broadcast.

Клиент вычисляет X-позицию всего текстового блока по его максимальной ширине.
Сервер сохраняет левое положение статистики через невидимую ширину-якорь:
последняя видимая строка append-текста дополняется пробелами до 200 символов.
Это эквивалент прежнего `%-200s`, но применяется после переноса строк, поэтому
не ломает UTF-8 и не добавляет лишних вертикальных строк.

### 19.4. Убрано мёртвое

Неиспользуемые геттеры и хуки без переопределений: `ScenarioBase::HasDoor` и
`ScenarioDoors::Has`, `GetScenarioFlags`, `ScenarioStep::GetComponentCount` и
`GetCompletionLogic`, `ComponentRegistry::GetRegisteredCount`,
`ScenarioParticipants::None`, `GroupScenarioBase::OnPlayerJoin/OnPlayerLeave`.
Поведение не меняется: вызывающих не было.

## 20. Полный аудит согласованности компонентов, редактора и AI-библиотеки

### 20.1. Сервер: найденные и исправленные ошибки

- `rank_ending`: при несортированных рангах побеждал последний подошедший порог, а не
  максимальный `min_score` (ранги `[{100,gold},{0,basic}]` при счёте 150 вели в `basic`).
  Теперь выбирается высший порог, при равенстве — первый по блюпринту.
- Шаги `any_of`: `IsConditionMet`/`GetBranchTarget` учитывали все компоненты, включая
  незапущенный «хвост» — на повторном визите шага он хранил `finished`/цель прошлого визита
  и мог завершить шаг или увести сценарий без запуска. Теперь учитываются только запущенные.
- Строгие enum: неизвестные значения `message.mode` (кроме `""`), `quest_action.action`,
  `door_control.action`, `group_set_lives.action`, `defeat_mobs.mode`,
  `dynamic_condition.condition_type/compare/item_scope` раньше молча трактовались как
  значение по умолчанию (опечатка `accept` превращалась в `reset`). Теперь блюпринт
  отклоняется при создании компонента — как и у остальных компонентов с enum.
- `character_restrictions` применялся в первый же тик и пропускал участников без персонажа
  (ещё спавнятся). Теперь ждёт персонажа у всех участников, как `teleport`.

### 20.2. Веб-редактор

- `actor_action`: для роли `behavior: follow` не было полей `target/distance/catch_up/run` —
  следование настраивалось только через `actor_create`. Поля добавлены (общий `target`).
- Роль `behavior: "fight"` (стоящий боец) сервер принимает, редактор не предлагал —
  добавлена опция и видимость `fight_tag/radius/power`.
- `actor_remove`: сервер читает `follow_camera` (камера остаётся на месте исчезновения),
  в редакторе поля не было — добавлены.
- Подпись пустого режима `message` «No message (server default)» → «Silent (send nothing)».

### 20.3. AI-библиотека (ai-schema.php)

- В манифесте ИИ получал только имена типов компонентов. Добавлена таблица
  `scenario_schema.component_fields` (поля, enum, обязательные, defaults по серверам),
  `step_fields` и описание `group_policy`; в cookbook — раздел `scenarios` (структура,
  тики vs секунды, правила ветвления all_of, переменные, цикл validate → analyze).
- Обучающий пример сценария учил битой форме `message {chat, delay}` — сервер читает
  `mode`+`text`. Пример исправлен, добавлен групповой пример с `group_policy`,
  `defeat_mobs` и `mob_attack` (ring/blast).
- Валидатор PHP теперь проверяет `call_step_id` (тип и существование цели), как остальные ссылки.

Поля компонентов в реестре редактора сверены с конструкторами сервера автоматически —
расхождений, кроме общих полей и наследованных, не найдено. Тесты: `mmoteeworlds_srv`
+ `run_scenario_variables.py` зелёные (добавлены проверки строгих enum и выбора ранга);
веб: compat/descriptions/logic/links/events/core/AI — всё зелёное.
