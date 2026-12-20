#include "default.h"

#include <game/server/core/scenarios/base/component_registry.h>

// One explicit instantiation per JSON `type`: the static member of ComponentRegistrar runs at
// start up and binds the class to the registry by its own `Name`. A new component adds a
// single line here - the registry never repeats a JSON string.
//
// The lists below follow the JSON names of default.h: the first block has no prefix and is
// created everywhere, then the `group_` block of the group form and the `dungeon_` block of the
// dungeon. The masks are declared by the classes themselves, the grouping here is only how a
// reader finds them.

// no prefix: every kind, every form
// actions.h
template struct ComponentRegistrar<ScenarioMessageComponent>;
template struct ComponentRegistrar<ScenarioEmoteComponent>;
template struct ComponentRegistrar<ScenarioFollowCameraComponent>;
template struct ComponentRegistrar<ScenarioTeleportComponent>;
template struct ComponentRegistrar<ScenarioMovingDisableComponent>;
template struct ComponentRegistrar<ScenarioRestoreResourcesComponent>;
template struct ComponentRegistrar<ScenarioQuestActionComponent>;
template struct ComponentRegistrar<ScenarioDoorComponent>;
template struct ComponentRegistrar<ScenarioCompleteComponent>;

// conditions.h
template struct ComponentRegistrar<ScenarioWaitComponent>;
template struct ComponentRegistrar<ScenarioDynamicConditionComponent>;
template struct ComponentRegistrar<ScenarioMovementConditionComponent>;
template struct ComponentRegistrar<ScenarioBranchRandomComponent>;
template struct ComponentRegistrar<ScenarioUseChatComponent>;
template struct ComponentRegistrar<ItemConditionComponent>;

// objectives.h
template struct ComponentRegistrar<ScenarioShootmarkersComponent>;
template struct ComponentRegistrar<ScenarioPickItemTaskComponent>;
template struct ComponentRegistrar<ScenarioDefeatMobsComponent>;

// group_: the group form only
// actions.h
template struct ComponentRegistrar<ScenarioGroupFlagsComponent>;
template struct ComponentRegistrar<ScenarioGroupLivesComponent>;
template struct ComponentRegistrar<ScenarioGroupSpawnComponent>;

// dungeon_: the dungeon only
// actions.h
template struct ComponentRegistrar<DungeonCompleteComponent>;

// objectives.h
template struct ComponentRegistrar<DungeonActivatePointComponent>;
