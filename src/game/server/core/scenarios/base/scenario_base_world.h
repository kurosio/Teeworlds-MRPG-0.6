#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_WORLD_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_WORLD_H

#include "scenario_base_group.h"

class WorldScenarioBase : public GroupScenarioBase
{
protected:
	int m_WorldID {};

public:
	WorldScenarioBase() = default;

	/**
	 * @brief Binds the game server and the world the scenario runs in.
	 *
	 * Called once by CScenarioWorldManager, right after construction; from then on the
	 * participants are filtered by that world (see GetPlayers below).
	 */
	void BindToWorld(CGS* pGS, int WorldID) noexcept
	{
		Bind(pGS);
		m_WorldID = WorldID;
	}

	int GetWorldID() const noexcept { return m_WorldID; }

	/**
	 * @brief Participants are filtered by the world: a player that left keeps his CID in the
	 * set until the manager drops it, and must not receive objectives, broadcasts or rewards.
	 */
	void ForEachClientID(const std::function<void(int)>& Func) const override;
	bool IsParticipant(int ClientID) const override;
	bool AddParticipant(int ClientID) override;

private:
	//! Whether the client is still in the world the scenario runs in (the world filter, once).
	bool IsInScenarioWorld(int ClientID) const;
};

#endif
