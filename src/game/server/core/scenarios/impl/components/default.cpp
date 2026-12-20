#include "default.h"

#include <game/server/core/scenarios/base/component_registry.h>

// One explicit instantiation per JSON `type`: the static member of ComponentRegistrar runs at
// start up and binds the class to the registry by its own `Name`. A new component adds a
// single line here - the registry never repeats a JSON string.

// actions.h
template struct ComponentRegistrar<ScenarioMessageComponent>;
template struct ComponentRegistrar<ScenarioEmoteComponent>;
template struct ComponentRegistrar<ScenarioFollowCameraComponent>;
template struct ComponentRegistrar<ScenarioTeleportComponent>;
template struct ComponentRegistrar<ScenarioMovingDisableComponent>;
template struct ComponentRegistrar<ScenarioRestoreResourcesComponent>;
template struct ComponentRegistrar<ScenarioQuestActionComponent>;
template struct ComponentRegistrar<ScenarioDoorComponent>;
template struct ComponentRegistrar<DungeonDoorControlComponent>;
template struct ComponentRegistrar<ScenarioGroupFlagsComponent>;
template struct ComponentRegistrar<ScenarioGroupLivesComponent>;
template struct ComponentRegistrar<ScenarioGroupSpawnComponent>;
template struct ComponentRegistrar<WorldGroupLivesComponent>;
template struct ComponentRegistrar<DungeonCompleteComponent>;
template struct ComponentRegistrar<WorldCompleteComponent>;

// conditions.h
template struct ComponentRegistrar<ScenarioWaitComponent>;
template struct ComponentRegistrar<ScenarioDynamicConditionComponent>;
template struct ComponentRegistrar<ScenarioMovementConditionComponent>;
template struct ComponentRegistrar<ScenarioQuestConditionComponent>;
template struct ComponentRegistrar<ScenarioBranchRandomComponent>;
template struct ComponentRegistrar<ScenarioUseChatComponent>;
template struct ComponentRegistrar<UniversalConditionItemComponent>;

// objectives.h
template struct ComponentRegistrar<ScenarioShootmarkersComponent>;
template struct ComponentRegistrar<ScenarioPickItemTaskComponent>;
template struct ComponentRegistrar<ScenarioDefeatMobsComponent>;
template struct ComponentRegistrar<DungeonActivatePointComponent>;
