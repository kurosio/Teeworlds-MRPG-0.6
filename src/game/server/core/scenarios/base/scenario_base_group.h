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
	void ForEachClientID(const std::function<void(int)>& Func) const override;
	bool IsParticipant(int ClientID) const override { return m_vParticipantIDs.contains(ClientID); }
	bool IsGroupScenario() const override { return true; }

	virtual bool AddParticipant(int ClientID);
	virtual bool RemoveParticipant(int ClientID);
	/**
	 * @brief Spends one group life for a participant; without lives left he leaves the group.
	 *
	 * The rule is the same for every group kind (dungeon, world), so it lives here instead of
	 * being written again in each mode: a death costs a life while the group still has one,
	 * otherwise the dead participant is dropped and the scenario ends once nobody is left.
	 * @return true when a life was spent, false when the participant had to be removed.
	 */
	bool SpendParticipantLife(int ClientID);
	const std::set<int>& GetParticipants() const { return m_vParticipantIDs; }
};

#endif
