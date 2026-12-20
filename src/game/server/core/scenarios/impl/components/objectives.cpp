#include "objectives.h"

#include <game/server/core/scenarios/base/component_registry.h>

// scenario objectives shared by every scenario kind
template struct ComponentRegistrar<ScenarioShootmarkersComponent>;
template struct ComponentRegistrar<ScenarioPickItemTaskComponent>;
