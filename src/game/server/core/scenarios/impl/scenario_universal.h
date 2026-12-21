#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_SCENARIO_UNIVERSAL_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_SCENARIO_UNIVERSAL_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_player.h>

/**
 * @brief Single-participant scenario built from a JSON blueprint (tutorial, quest scene).
 *
 * A configured extra life keeps the run paused until respawn.
 */
class CUniversalScenario final : public PlayerScenarioBase
{
	bool m_WaitingForRespawn {};

public:
	explicit CUniversalScenario(const nlohmann::json& Blueprint) { SetBlueprint(Blueprint); }

	int GetSceneKind() const override { return SCENEKIND_UNIVERSAL; }

protected:
	void OnScenarioStart() override { m_WaitingForRespawn = false; }
	bool OnStopConditions() override;
};

#endif
