#include "scenario_eidolon.h"

#include <game/server/gamecontext.h>
#include <game/server/playerbot.h>

bool CEidolonScenario::OnStopConditions()
{
	auto* pBot = dynamic_cast<CPlayerBot*>(GetPlayer());
	if(!pBot || !pBot->GetCharacter())
		return true;

	auto* pOwner = pBot->GetEidolonOwner();
	return !pOwner || !pOwner->GetCharacter();
}
