#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PLAYER_AWARE_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PLAYER_AWARE_H

#include <scenarios/base/scenario_base.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

/**
 * @class PlayerAwareComponent
 * @brief Base of the components that work with the participants of any scenario kind.
 *
 * Derive from this class when the component makes sense for a tutorial, a dungeon and a
 * world alike (messages, objectives, conditions). The scenario answers who participates, so
 * the component never asks which kind it is running in.
 *
 * @code
 * class ScenarioWaitComponent final : public PlayerAwareComponent
 * {
 *     ...
 *     void OnActiveImpl() override { Finish(); }
 * };
 * @endcode
 *
 * Iteration helpers are templates on purpose: the lambdas stay inline, and a per-tick loop
 * neither builds a player vector nor pays the std::function indirection. Use GetPlayers()
 * only when the list itself is needed (counting, std::all_of / std::any_of).
 */
class PlayerAwareComponent : public StepComponent<ScenarioBase>
{
protected:
	//! Participants as a list. Allocates; prefer ForEachScenarioPlayer() in per-tick code.
	std::vector<CPlayer*> GetPlayers() const
	{
		const ScenarioBase* pScenario = Scenario();
		return pScenario ? pScenario->GetPlayers() : std::vector<CPlayer*>();
	}

	//! Visits every participant that is currently connected. No allocation.
	template<typename F>
	void ForEachScenarioPlayer(F&& Func) const
	{
		const ScenarioBase* pScenario = Scenario();
		if(!pScenario)
			return;

		CGS* pGS = pScenario->GS();
		if(!pGS)
			return;

		pScenario->ForEachClientID([&Func, pGS](int ClientID)
		{
			if(CPlayer* pPlayer = pGS->GetPlayer(ClientID))
				Func(pPlayer);
		});
	}

	//! Visits the client ids of the participants (for broadcasts that do not need a player).
	template<typename F>
	void ForEachScenarioClientID(F&& Func) const
	{
		if(const ScenarioBase* pScenario = Scenario())
			pScenario->ForEachClientID(Func);
	}
};

#endif
