#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PLAYER_AWARE_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PLAYER_AWARE_H

#include <scenarios/base/scenario_base.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

/**
 * @class PlayerAwareComponent
 * @brief Convenience base for components that work with scenario participants.
 *
 * The scenario itself answers who takes part (ScenarioBase::GetPlayers / ForEachClientID), so
 * a component does not care whether it runs inside a single-player scenario (tutorial, quest
 * scene) or a group scenario (dungeon, world). Keep this mixin thin: it only shortens the
 * call sites, all the knowledge lives in the scenario bases.
 *
 * Iteration helpers are templates on purpose: the lambdas stay inline and a per-tick loop over
 * the participants neither builds a player list nor goes through std::function indirection.
 * Use GetPlayers() only when the list itself is needed (counting, std::all_of/any_of).
 */
template<typename T>
class PlayerAwareComponent : public Component<ScenarioBase, T>
{
protected:
	std::vector<CPlayer*> GetPlayers() const
	{
		const ScenarioBase* pScenario = this->Scenario();
		return pScenario ? pScenario->GetPlayers() : std::vector<CPlayer*>();
	}

	template<typename F>
	void ForEachScenarioPlayer(F&& Func) const
	{
		const ScenarioBase* pScenario = this->Scenario();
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

	template<typename F>
	void ForEachScenarioClientID(F&& Func) const
	{
		if(const ScenarioBase* pScenario = this->Scenario())
			pScenario->ForEachClientID(Func);
	}
};

#endif
