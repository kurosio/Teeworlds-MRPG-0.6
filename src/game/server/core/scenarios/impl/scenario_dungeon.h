#ifndef GAME_SERVER_CORE_SCENARIOS_SCENARIO_DUNGEON_H
#define GAME_SERVER_CORE_SCENARIOS_SCENARIO_DUNGEON_H

#include <scenarios/base/scenario_base_group.h>

/**
 * @brief Group scenario owned by the dungeon mode.
 *
 * Registers its blueprint and nothing else: the steps come from the base class, and doors,
 * objectives and every other step effect belong to the shared components.
 */
class CDungeonScenario final : public GroupScenarioBase
{
public:
	explicit CDungeonScenario(const nlohmann::json& Blueprint) { SetBlueprint(Blueprint); }

	std::string_view CompletionComponent() const override { return "dungeon_complete"; }

protected:
	//! "Completed" means finished for the dungeon mode: it stops the run and awards the group.
	void OnScenarioComplete() override;
};

#endif
