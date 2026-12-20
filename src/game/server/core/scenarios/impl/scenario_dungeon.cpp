#include "scenario_dungeon.h"

#include <game/server/gamecontext.h>

void CDungeonScenario::OnSetupScenario()
{
	SetupFromBlueprint(m_JsonData);
}
