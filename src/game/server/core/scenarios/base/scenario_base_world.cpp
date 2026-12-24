#include "scenario_base_world.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>

bool WorldScenarioBase::IsInScenarioWorld(int ClientID) const
{
	const auto* pGS = GS();
	const auto* pPlayer = pGS ? pGS->GetPlayer(ClientID) : nullptr;
	return pPlayer && pPlayer->GetCurrentWorldID() == m_WorldID;
}

void WorldScenarioBase::ForEachClientID(const std::function<void(int)>& Func) const
{
	GroupScenarioBase::ForEachClientID([&](int ClientID)
	{
		if(IsInScenarioWorld(ClientID))
			Func(ClientID);
	});
}

bool WorldScenarioBase::IsParticipant(int ClientID) const
{
	return IsInScenarioWorld(ClientID) && GroupScenarioBase::IsParticipant(ClientID);
}

bool WorldScenarioBase::AddParticipant(int ClientID)
{
	if(!IsInScenarioWorld(ClientID))
		return false;

	return GroupScenarioBase::AddParticipant(ClientID);
}
