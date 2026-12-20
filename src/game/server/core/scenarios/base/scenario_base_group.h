#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_GROUP_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_GROUP_H

#include "scenario_base.h"

#include <set>

/**
 * @brief Scenario driven for a set of participants (dungeon, world).
 *
 * The participant set is the single source of truth for every question the base class
 * asks (players, client ids, mask); members are added and removed at runtime, so nothing
 * here caches a player list.
 */
class GroupScenarioBase : public ScenarioBase
{
protected:
	std::set<int> m_vParticipantIDs {};

	bool OnPauseConditions() override;
	bool OnStopConditions() override;
	void OnScenarioEnd() override;
	virtual void OnPlayerJoin(int ClientID) { }
	virtual void OnPlayerLeave(int ClientID, bool scenarioEnding) { }

public:
	GroupScenarioBase() = default;

	bool HasPlayer(CPlayer* pPlayer) const;
	std::vector<CPlayer*> GetPlayers() const override;
	void ForEachClientID(const std::function<void(int)>& Func) const override;
	int64_t GetClientsMask() const override;
	bool IsParticipant(int ClientID) const override { return m_vParticipantIDs.contains(ClientID); }
	bool IsGroupScenario() const override { return true; }

	virtual bool AddParticipant(int ClientID);
	virtual bool RemoveParticipant(int ClientID);
	const std::set<int>& GetParticipants() const { return m_vParticipantIDs; }
};

#endif
