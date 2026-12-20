#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_WORLD_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_WORLD_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/impl/scenario_world.h>

#include <generated/server_data.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include "group.h"

/**
 * @file world.h
 * @brief Step components that only make sense inside the world (open world) scenario.
 */

/**
 * @class WorldGroupLivesComponent
 * @brief Sets, adds or subtracts the group lives of a world scenario.
 *
 * Same behaviour as set_group_lives, registered under the legacy name that the world
 * blueprints (server_data/*.json) already use. The JSON contract is unchanged.
 */
class WorldGroupLivesComponent final : public ScenarioGroupLivesComponent
{
public:
	explicit WorldGroupLivesComponent(const nlohmann::json& j)
		: ScenarioGroupLivesComponent(j) { }

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "world_group_lives";
};

/**
 * @class WorldCompleteComponent
 * @brief Ends the world scenario and hands out the rewards configured by the world context.
 *
 * JSON fields: successful (bool, default true).
 */
class WorldCompleteComponent final : public StepComponent<CWorldScenario>
{
	bool m_Successful {};

	void GiveRewards(CPlayer* pPlayer) const
	{
		for(const auto& Reward : Scenario()->GetContextRewards())
		{
			auto* pItem = pPlayer->GetItem(Reward.m_ItemID);
			if(!pItem || random_float(100.0f) > Reward.m_Chance)
				continue;

			pItem->Add(Reward.m_Value, 0, 0, 0, false);
			GS()->Chat(pPlayer->GetCID(), "Scenario reward: {} x{}.", pItem->Info()->GetName(), Reward.m_Value);
		}
	}

public:
	explicit WorldCompleteComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Successful = j.value("successful", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "world_complete";

private:
	void OnStartImpl() override
	{
		const int SoundId = m_Successful ? SOUND_GAME_DONE : SOUND_GAME_WANTED;
		Scenario()->ForEachClientID([this, SoundId](int ClientID)
		{
			auto* pPlayer = GS()->GetPlayer(ClientID);
			if(!pPlayer)
				return;

			GS()->CreatePlayerSound(ClientID, SoundId);
			if(m_Successful)
				GiveRewards(pPlayer);
		});

		m_NextStepId = END_SCENARIO_STEP_ID;
		Finish();
	}
};

#endif
