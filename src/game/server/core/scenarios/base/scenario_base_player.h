#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_PLAYER_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_PLAYER_H

#include "scenario_base.h"

/**
 * @brief Scenario of a single participant (tutorial, quest scene, eidolon bot).
 *
 * Everything the base class asks about participants is answered by the one client id the
 * scenario is bound to, so a component never has to guess who it is working for.
 */
class PlayerScenarioBase : public ScenarioBase
{
protected:
	int m_ClientID {};

	bool OnPauseConditions() override;
	bool OnStopConditions() override;

public:
	PlayerScenarioBase() = default;

	/**
	 * @brief Binds the client the scenario runs for.
	 *
	 * The scenario managers call it once, right after construction and before Start(): the
	 * blueprint is already parsed for that client.
	 */
	void BindToClient(CGS* pGS, int ClientID, int ScenarioID = 0) noexcept
	{
		Bind(pGS, ScenarioID);
		m_ClientID = ClientID;
	}

	int GetClientID() const noexcept { return m_ClientID; }
	CPlayer* GetPlayer() const;

	std::vector<CPlayer*> GetPlayers() const override;
	void ForEachClientID(const std::function<void(int)>& Func) const override;
	int64_t GetClientsMask() const override;
	bool IsParticipant(int ClientID) const override { return m_ClientID == ClientID; }
	int GetObjectiveOwnerID() const override { return m_ClientID; }
};

#endif
