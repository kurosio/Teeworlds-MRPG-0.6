#ifndef GAME_SERVER_CORE_SCENARIOS_SCENARIO_DUNGEON_H
#define GAME_SERVER_CORE_SCENARIOS_SCENARIO_DUNGEON_H

#include <scenarios/base/scenario_base_group.h>

/**
 * @brief Group scenario owned by the dungeon mode.
 *
 * Holds the blueprint only: doors, objectives and every other step effect belong to the
 * scenario base and the shared components, so the dungeon kind has nothing to maintain.
 */
class CDungeonScenario final : public GroupScenarioBase
{
	nlohmann::json m_JsonData {};

public:
	explicit CDungeonScenario(const nlohmann::json& jsonData) : m_JsonData(jsonData) { }

protected:
	void OnSetupScenario() override;
	//! "Completed" means finished for the dungeon mode: it stops the run and awards the group.
	void OnScenarioComplete() override;
};

#endif
