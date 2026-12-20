#include "default.h"

#include <game/server/core/scenarios/base/component_registry.h>

// presentation
template struct ComponentRegistrar<ScenarioMessageComponent>;
template struct ComponentRegistrar<ScenarioFollowCameraComponent>;
template struct ComponentRegistrar<ScenarioWaitComponent>;
template struct ComponentRegistrar<ScenarioEmoteComponent>;

// player actions
template struct ComponentRegistrar<ScenarioTeleportComponent>;
template struct ComponentRegistrar<ScenarioMovingDisableComponent>;
template struct ComponentRegistrar<ScenarioRestoreResourcesComponent>;

// conditions
template struct ComponentRegistrar<ScenarioDynamicConditionComponent>;
template struct ComponentRegistrar<ScenarioMovementConditionComponent>;

// quests
template struct ComponentRegistrar<ScenarioQuestActionComponent>;
template struct ComponentRegistrar<ScenarioQuestConditionComponent>;

// logic
template struct ComponentRegistrar<ScenarioBranchRandomComponent>;
template struct ComponentRegistrar<ScenarioUseChatComponent>;

// combat
template struct ComponentRegistrar<ScenarioDefeatMobsComponent>;

// group
template struct ComponentRegistrar<ScenarioGroupFlagsComponent>;
template struct ComponentRegistrar<ScenarioGroupLivesComponent>;
template struct ComponentRegistrar<ScenarioGroupSpawnComponent>;
