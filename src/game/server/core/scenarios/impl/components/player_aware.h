#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PLAYER_AWARE_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PLAYER_AWARE_H

#include <scenarios/base/scenario_base.h>

#include <game/server/player.h>

/**
 * @class PlayerAwareComponent
 * @brief Convenience base for components that work with scenario participants.
 *
 * The scenario itself answers who takes part (ScenarioBase::GetPlayers), so a component
 * does not care whether it runs inside a single-player scenario (tutorial, quest scene)
 * or a group scenario (dungeon, world). Keep this mixin thin: it only shortens the call
 * sites, all the knowledge lives in the scenario bases.
 */
template<typename T>
class PlayerAwareComponent : public Component<ScenarioBase, T>
{
protected:
	std::vector<CPlayer*> GetPlayers() const
	{
		const ScenarioBase* pScenario = this->Scenario();
		return pScenario ? pScenario->GetPlayers() : std::vector<CPlayer*> {};
	}

	void ForEachScenarioPlayer(const std::function<void(CPlayer*)>& Func) const
	{
		for(auto* pPlayer : GetPlayers())
		{
			if(pPlayer)
				Func(pPlayer);
		}
	}

	void ForEachScenarioClientID(const std::function<void(int)>& Func) const
	{
		if(const ScenarioBase* pScenario = this->Scenario())
			pScenario->ForEachClientID(Func);
	}
};

#endif
