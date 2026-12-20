#ifndef GAME_SERVER_CORE_SCENARIOS_SCENARIO_DUNGEON_H
#define GAME_SERVER_CORE_SCENARIOS_SCENARIO_DUNGEON_H

#include <scenarios/base/scenario_base_group.h>

#include <game/server/core/entities/logic/base_door.h>

/**
 * @brief Group scenario owned by the dungeon mode.
 *
 * Holds the dungeon specific state only (its own doors); every step component is shared and
 * registered from components/default.h and components/dungeon.h.
 */
class CDungeonScenario final : public GroupScenarioBase
{
	struct GroupDoor
	{
		vec2 m_Pos {};
		std::unique_ptr<CEntityBaseDoor> m_EntPtr {};
	};

	nlohmann::json m_JsonData {};
	std::map<std::string, GroupDoor> m_vpDoors {};

public:
	explicit CDungeonScenario(const nlohmann::json& jsonData);
	~CDungeonScenario() override = default;

	void CreateGroupDoor(const std::string& Key, const vec2& Pos);
	void RemoveGroupDoor(const std::string& Key);

protected:
	void OnSetupScenario() override;
	void ProcessStep(const nlohmann::json& step);
};

#endif
