#include "default.h"

#include "attacks.h"

#include <game/server/core/scenarios/base/component_registry.h>

// One explicit instantiation per JSON `type`: the static member of ComponentRegistrar runs at
// start up and binds the class to the registry by its own `Name`. A new component adds a
// single line here - the registry never repeats a JSON string.
//
template struct ComponentRegistrar<ScenarioSetVariable>;
template struct ComponentRegistrar<ScenarioRandomVariable>;
template struct ComponentRegistrar<ScenarioBranchVariable>;
template struct ComponentRegistrar<ScenarioMessageComponent>;
template struct ComponentRegistrar<ScenarioEmoteComponent>;
template struct ComponentRegistrar<ScenarioFollowCameraComponent>;
template struct ComponentRegistrar<ScenarioCameraComponent>;
template struct ComponentRegistrar<ScenarioTeleportComponent>;
template struct ComponentRegistrar<ScenarioCharacterRestrictionsComponent>;
template struct ComponentRegistrar<ScenarioCinematicComponent>;
template struct ComponentRegistrar<ScenarioSoundComponent>;
template struct ComponentRegistrar<ScenarioRestoreResourcesComponent>;
template struct ComponentRegistrar<ScenarioQuestActionComponent>;
template struct ComponentRegistrar<ScenarioDoorComponent>;
template struct ComponentRegistrar<ScenarioCompleteComponent>;

// attacks.h
template struct ComponentRegistrar<ScenarioMobAttackComponent>;

// conditions.h
template struct ComponentRegistrar<ScenarioWaitComponent>;
template struct ComponentRegistrar<ScenarioCheckComponent>;
template struct ComponentRegistrar<ScenarioSpawnMobs>;
template struct ComponentRegistrar<ScenarioMobControl>;
template struct ComponentRegistrar<ScenarioMobCondition>;
template struct ComponentRegistrar<ScenarioMobDistanceCondition>;
template struct ComponentRegistrar<ScenarioDynamicConditionComponent>;
template struct ComponentRegistrar<ScenarioMovementConditionComponent>;
template struct ComponentRegistrar<ScenarioBranchRandomComponent>;
template struct ComponentRegistrar<ScenarioUseChatComponent>;
template struct ComponentRegistrar<ScenarioChoiceComponent>;
template struct ComponentRegistrar<ItemConditionComponent>;

// objectives.h
template struct ComponentRegistrar<ScenarioShootmarkersComponent>;
template struct ComponentRegistrar<ScenarioWorldObjectiveComponent>;
template struct ComponentRegistrar<ScenarioPickItemTaskComponent>;
template struct ComponentRegistrar<ScenarioDefeatMobsComponent>;
template struct ComponentRegistrar<ScenarioRankEndingComponent>;

// actions.h
template struct ComponentRegistrar<ScenarioGroupFlagsComponent>;
template struct ComponentRegistrar<ScenarioGroupLivesComponent>;
template struct ComponentRegistrar<ScenarioGroupSpawnComponent>;

template struct ComponentRegistrar<DungeonCompleteComponent>;

// objectives.h
template struct ComponentRegistrar<ActivatePointComponent>;

// actors.h
template struct ComponentRegistrar<ScenarioActorCreateComponent>;
template struct ComponentRegistrar<ScenarioActorActionComponent>;
template struct ComponentRegistrar<ScenarioActorRemoveComponent>;
