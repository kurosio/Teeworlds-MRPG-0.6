#include "doors.h"

#include <game/server/core/scenarios/base/component_registry.h>

// one component, two JSON names (universal blueprints use the first, dungeon blueprints the second)
template struct ComponentRegistrar<ScenarioDoorComponent>;
template struct ComponentRegistrar<DungeonDoorControlComponent>;
