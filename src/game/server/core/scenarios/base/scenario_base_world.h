#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_WORLD_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_WORLD_H

#include "scenario_base_group.h"

class WorldScenarioBase : public GroupScenarioBase
{
	friend class CScenarioWorldManager;

protected:
	int m_WorldID {};

public:
	explicit WorldScenarioBase(int Flags = FLAG_NONE) : GroupScenarioBase(Flags) { }

	int GetWorldID() const { return m_WorldID; }

	/**
	 * @brief Participants are filtered by the world: a player that left keeps his CID in the
	 * set until the manager drops it, and must not receive objectives, broadcasts or rewards.
	 */
	std::vector<CPlayer*> GetPlayers() const override;
	void ForEachClientID(const std::function<void(int)>& Func) const override;
	int64_t GetClientsMask() const override;
	bool IsParticipant(int ClientID) const override;
	bool AddParticipant(int ClientID) override;
};

#endif
