#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_PLAYER_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_PLAYER_H

#include "scenario_base.h"

/**
 * @brief Scenario of a single participant (tutorial, quest scene).
 *
 * Everything the base class asks about participants is answered by the one client id
 * the scenario is bound to.
 */
class PlayerScenarioBase : public ScenarioBase
{
	friend class CScenarioPlayerManager;

protected:
	int m_ClientID {};
	bool OnPauseConditions() override;
	bool OnStopConditions() override;

public:
	explicit PlayerScenarioBase(int Flags = FLAG_NONE) : ScenarioBase(Flags) { }
	CPlayer* GetPlayer() const;
	int GetClientID() const { return m_ClientID; }

	std::vector<CPlayer*> GetPlayers() const override;
	void ForEachClientID(const std::function<void(int)>& Func) const override;
	int64_t GetClientsMask() const override;
	bool IsParticipant(int ClientID) const override { return m_ClientID == ClientID; }
	int GetObjectiveOwnerID() const override { return m_ClientID; }
};

#endif
