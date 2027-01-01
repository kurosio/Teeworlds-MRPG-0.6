#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_SCENARIO_EIDOLON_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_SCENARIO_EIDOLON_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_player.h>

/**
 * @brief Keep-alive scenario of an eidolon bot.
 *
 * The scenario has no steps: it only owns the lifetime of the bot avatar, so it exists as
 * long as the bot, its character and its owner are alive. All the eidolon behaviour lives in
 * the bot AI (game/server/core/components/eidolon/eidolon_ai.cpp), not in a step component.
 */
class CEidolonScenario final : public PlayerScenarioBase
{
public:
	CEidolonScenario() = default;

	//! The scenario has no steps, so no component is ever created for it: universal by default.
	int GetSceneKind() const override { return SCENEKIND_UNIVERSAL; }

protected:
	bool OnStopConditions() override;
};

#endif
