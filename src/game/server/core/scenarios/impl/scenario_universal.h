#ifndef GAME_SERVER_CORE_SCENARIOS_SCENARIO_TUTORIAL_H
#define GAME_SERVER_CORE_SCENARIOS_SCENARIO_TUTORIAL_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_player.h>
#include <scenarios/entities/personal_door.h>

#include <game/server/core/tools/event_listener.h>

class CEntityPersonalDoor;

/**
 * @brief Single-participant scenario built from a JSON blueprint (tutorial, quest scene).
 *
 * Owns the player specific pieces only (personal doors). Steps that are useful for any
 * scenario kind -- collect items, destroy markers, messages, conditions -- are registered
 * from components/default.h and components/objectives.h and are not bound to this class.
 */
class CUniversalScenario : public PlayerScenarioBase, public IEventListener
{
	nlohmann::json m_JsonData {};

	struct PersonalDoor
	{
		vec2 m_Pos {};
		std::unique_ptr<CEntityPersonalDoor> m_EntPtr {};
	};
	std::map<std::string, PersonalDoor> m_vpPersonalDoors {};

public:
	CUniversalScenario(const nlohmann::json& jsonData);
	~CUniversalScenario() override;

	void CreatePersonalDoor(const std::string& key, const vec2& pos);
	void RemovePersonalDoor(const std::string& key);

protected:
	bool OnStopConditions() override;
	void OnSetupScenario() override;
	void ProcessStep(const nlohmann::json& step);
};

#endif
