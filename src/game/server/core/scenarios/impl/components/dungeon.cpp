#include "dungeon.h"

#include <game/server/core/scenarios/base/component_registry.h>

template struct ComponentRegistrar<DungeonDoorControlComponent>;
template struct ComponentRegistrar<DungeonActivatePointComponent>;
template struct ComponentRegistrar<DungeonCompleteComponent>;
