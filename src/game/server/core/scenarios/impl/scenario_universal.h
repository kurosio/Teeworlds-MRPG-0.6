#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_SCENARIO_UNIVERSAL_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_SCENARIO_UNIVERSAL_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_player.h>

/**
 * @brief Single-participant scenario built from a JSON blueprint (tutorial, quest scene).
 *
 * Holds the blueprint and the stop rule only. Everything a step does (messages, doors,
 * objectives, conditions, mobs) is a component registered from components/, and the doors and
 * objective entities are owned by the scenario base, so this class has no per-kind state to
 * maintain.
 */
class CUniversalScenario final : public PlayerScenarioBase
{
	nlohmann::json m_JsonData {};

public:
	explicit CUniversalScenario(const nlohmann::json& jsonData) : m_JsonData(jsonData) { }

protected:
	bool OnStopConditions() override;
	void OnSetupScenario() override;
};

#endif
