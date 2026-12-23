#include "scenario_base_group.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/core/scenarios/managers/scenario_group_manager.h>
#include <game/server/core/scenarios/managers/scenario_world_manager.h>

#include <algorithm>
#include <vector>

bool GroupScenarioBase::HasPlayer(CPlayer* pPlayer) const
{
	return pPlayer && IsParticipant(pPlayer->GetCID());
}

void GroupScenarioBase::ForEachClientID(const std::function<void(int)>& Func) const
{
	for(const int ClientID : m_vParticipantIDs)
		Func(ClientID);
}

bool GroupScenarioBase::OnPauseConditions()
{
	return std::ranges::all_of(m_vParticipantIDs, [this](int id) { return !GS()->GetPlayerChar(id); });
}

bool GroupScenarioBase::OnStopConditions()
{
	return m_vParticipantIDs.empty();
}

void GroupScenarioBase::OnScenarioEnd()
{
	std::vector<int> participants(m_vParticipantIDs.begin(), m_vParticipantIDs.end());
	for(int id : participants)
		RemoveParticipant(id);
}
bool GroupScenarioBase::AddParticipant(int ClientID)
{
	if(ClientID < 0 || ClientID >= MAX_PLAYERS || m_vParticipantIDs.contains(ClientID))
		return false;
	if(GS())
	{
		if(GS()->ScenarioGroupManager()->HasParticipant(ClientID, GetScenarioID()))
			return false;
		if(GS()->ScenarioWorldManager()->GetActiveScenarioByPlayer(ClientID))
			return false;
	}
	if(!m_vParticipantIDs.insert(ClientID).second)
		return false;

	OnPlayerJoin(ClientID);
	return true;
}
bool GroupScenarioBase::RemoveParticipant(int ClientID)
{
	if(m_vParticipantIDs.erase(ClientID) == 0)
		return false;

	OnPlayerLeave(ClientID, !IsRunning());
	return true;
}

bool GroupScenarioBase::SpendParticipantLife(int ClientID)
{
	if(ConsumeLife())
		return true;

	RemoveParticipant(ClientID);
	return false;
}
