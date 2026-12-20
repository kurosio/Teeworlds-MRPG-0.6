#include "scenario_base_group.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>

// GroupScenarioBase
bool GroupScenarioBase::HasPlayer(CPlayer* pPlayer) const
{
	return pPlayer && IsParticipant(pPlayer->GetCID());
}

std::vector<CPlayer*> GroupScenarioBase::GetPlayers() const
{
	auto view = m_vParticipantIDs
				| std::views::transform([this](int CID) { return GS()->GetPlayer(CID); })
				| std::views::filter([](CPlayer* pPtr) { return pPtr != nullptr; });
	return { view.begin(), view.end() };
}

void GroupScenarioBase::ForEachClientID(const std::function<void(int)>& Func) const
{
	for(const int ClientID : m_vParticipantIDs)
		Func(ClientID);
}

int64_t GroupScenarioBase::GetClientsMask() const
{
	int64_t Mask = 0;
	for(const int ClientID : m_vParticipantIDs)
	{
		if(ClientID >= 0 && ClientID < MAX_PLAYERS)
			Mask |= CmaskOne(ClientID);
	}
	return Mask;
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

	auto [it, inserted] = m_vParticipantIDs.insert(ClientID);
	if(inserted)
		OnPlayerJoin(ClientID);

	return inserted;
}
bool GroupScenarioBase::RemoveParticipant(int ClientID)
{
	if(m_vParticipantIDs.erase(ClientID) > 0)
	{
		OnPlayerLeave(ClientID, !IsRunning());
		return true;
	}

	return false;
}

bool GroupScenarioBase::ConsumeGroupLife()
{
	if(m_GroupLives <= 0)
		return false;

	--m_GroupLives;
	return true;
}
