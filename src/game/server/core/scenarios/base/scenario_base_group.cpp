#include "scenario_base_group.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <algorithm>
#include <vector>

bool GroupScenarioBase::HasPlayer(CPlayer* pPlayer) const
{
	return pPlayer && IsParticipant(pPlayer->GetCID());
}

void GroupScenarioBase::ForEachClientID(const std::function<void(int)>& Func) const
{
	// Func may remove participants (a lethal hit spends the last group life), so the next one is
	// looked up again instead of advancing an iterator that could point to an erased node.
	for(auto It = m_vParticipantIDs.begin(); It != m_vParticipantIDs.end();)
	{
		const int ClientID = *It;
		if(!IsDetached(ClientID))
			Func(ClientID);
		It = m_vParticipantIDs.upper_bound(ClientID);
	}
}

bool GroupScenarioBase::OnPauseConditions()
{
	return std::ranges::all_of(m_vParticipantIDs, [this](int id) { return IsDetached(id) || !GS()->GetPlayerChar(id); });
}

bool GroupScenarioBase::OnStopConditions()
{
	return std::ranges::all_of(m_vParticipantIDs, [this](int ID) { return IsDetached(ID); });
}

void GroupScenarioBase::OnScenarioEnd()
{
	std::vector<int> participants(m_vParticipantIDs.begin(), m_vParticipantIDs.end());
	for(int id : participants)
		RemoveParticipant(id);
}
bool GroupScenarioBase::AddParticipant(int ClientID)
{
	if(ClientID < 0 || ClientID >= MAX_PLAYERS)
		return false;

	// one lookup: insert reports whether the client was not a member yet
	return m_vParticipantIDs.insert(ClientID).second;
}
bool GroupScenarioBase::RemoveParticipant(int ClientID)
{
	if(!m_vParticipantIDs.erase(ClientID))
		return false;
	ClearCinematic(ClientID);
	ForgetDetachedClient(ClientID);
	return true;
}

bool GroupScenarioBase::SpendParticipantLife(int ClientID)
{
	if(ConsumeLife())
		return true;

	RemoveParticipant(ClientID);
	return false;
}
