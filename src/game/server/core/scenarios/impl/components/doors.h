#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_DOORS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_DOORS_H

#include <scenarios/base/scenario_base.h>

#include "player_aware.h"

/**
 * @file doors.h
 * @brief The door component of a scenario step — one implementation for every scenario kind.
 *
 * A door belongs to the scenario and is addressed by `key`, so one step can create it and a
 * later step can remove it. Who the door blocks (and who sees it) is decided by the scenario:
 * the participants of a single-player scenario, of a dungeon or of a world.
 *
 * @code{.json}
 * { "type": "universal_door_control", "key": "door_1_1",
 *   "position": { "x": 1049, "y": 1009 }, "action": "create" }
 * { "type": "universal_door_control", "key": "door_1_1", "action": "remove",
 *   "next_step_id": "part_1_2" }
 * @endcode
 *
 * Fields: `key` (string, required), `position` (vec2, used by "create"), `action`
 * ("create" default, or "remove").
 */
class ScenarioDoorComponent : public PlayerAwareComponent
{
	enum class EAction { Create, Remove };

	std::string m_Key {};
	vec2 m_Position {};
	EAction m_Action { EAction::Create };

public:
	explicit ScenarioDoorComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Key = j.value("key", "");
		m_Position = j.value("position", vec2 {});
		m_Action = j.value("action", "create") == "remove" ? EAction::Remove : EAction::Create;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "universal_door_control";

private:
	void OnStartImpl() override
	{
		// an anonymous door could never be removed again
		if(m_Key.empty())
		{
			Finish();
			return;
		}

		if(m_Action == EAction::Create)
			Scenario()->CreateDoor(m_Key, m_Position);
		else
			Scenario()->RemoveDoor(m_Key);

		Finish();
	}
};

/**
 * @brief The very same door under the JSON name the dungeon blueprints already use.
 *
 * Only the name differs: the fields (`key`, `position`, `action`) and the behaviour are
 * identical, so the two names never drift apart.
 */
class DungeonDoorControlComponent final : public ScenarioDoorComponent
{
public:
	explicit DungeonDoorControlComponent(const nlohmann::json& j)
		: ScenarioDoorComponent(j) { }

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dungeon_door_control";
};

#endif
