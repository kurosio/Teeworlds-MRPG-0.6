#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_OBJECTIVES_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_OBJECTIVES_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/entities/item_pickup_objective.h>
#include <scenarios/entities/shootmarker_objective.h>

#include <game/server/gamecontext.h>

#include "player_aware.h"

/**
 * @file objectives.h
 * @brief Objective components shared by every scenario kind.
 *
 * The two components below were introduced for the single-player universal scenario and
 * they keep their JSON names, but nothing in them is player specific anymore: the scenario
 * answers who participates, so the same step works for a tutorial, a quest scene, a
 * dungeon and a world objective.
 */

/**
 * @class ScenarioShootmarkersComponent
 * @brief Step: destroy every shooting marker of the step.
 *
 * JSON: { "type": "universal_shootmarkers", "markers": [ { "position": {x, y}, "health": 3 } ] }
 *
 * The JSON name is the original one and is kept for backwards compatibility: existing
 * blueprints and stored ScenarioData reference it.
 */
class ScenarioShootmarkersComponent final : public PlayerAwareComponent
{
	CShootmarkerObjective m_Objective {};
	std::vector<CShootmarkerObjective::Marker> m_vMarkers {};

public:
	explicit ScenarioShootmarkersComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		if(const auto it = j.find("markers"); it != j.end() && it->is_array())
		{
			m_vMarkers.reserve(it->size());
			for(const auto& MarkerJson : *it)
			{
				const int Health = MarkerJson.value("health", 1);
				if(Health <= 0)
					continue;

				m_vMarkers.emplace_back(MarkerJson.value("position", vec2 {}), Health);
			}
		}
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "universal_shootmarkers";

private:
	void AnnounceObjective() const
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameAlert, Server()->TickSpeed(), "Shoot the targets!");
		});
	}

	void OnStartImpl() override
	{
		m_Objective.Setup(GS(), m_vMarkers, Scenario()->GetObjectiveOwnerID(), Scenario()->GetClientsMask());

		// nothing to shoot: the step must not stall on an empty or invalid marker list
		if(m_Objective.IsCompleted())
			Finish();
	}

	void OnActiveImpl() override
	{
		// participants of a group scenario can join after the markers were created
		m_Objective.SetMask(Scenario()->GetClientsMask());

		if(Scenario()->IsSecondBoundary())
			AnnounceObjective();

		if(m_Objective.IsCompleted())
			Finish();
	}

	void OnEndImpl() override
	{
		// the step is over: no marker may stay in the world for the next step
		m_Objective.Reset();
	}
};

/**
 * @class ScenarioPickItemTaskComponent
 * @brief Step: participants have to pick up a dropped item.
 *
 * JSON: { "type": "universal_pick_item_task", "position": {x, y}, "item": { "id": 5, "value": 1 },
 *         "chat": "...", "broadcast": "..." }
 *
 * Every participant gets own drop, so in a group the objective can not be completed by a
 * teammate. The JSON name is the original one and is kept for backwards compatibility.
 */
class ScenarioPickItemTaskComponent final : public PlayerAwareComponent
{
	vec2 m_Pos {};
	CItem m_Item {};
	std::string m_Chat {};
	std::string m_Broadcast {};

	CItemPickupObjective m_Objective {};
	bool m_ObjectiveStarted {};

public:
	explicit ScenarioPickItemTaskComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Pos = j.value("position", vec2 {});
		m_Chat = j.value("chat", "");
		m_Broadcast = j.value("broadcast", "");
		if(j.contains("item"))
			j["item"].get_to(m_Item);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "universal_pick_item_task";

private:
	/**
	 * @brief Creates the drops once the participant list is known.
	 * @return false while the step has nothing to do yet (waiting for participants, or the
	 *         step finished because every participant already owns the item).
	 */
	bool TryStartObjective()
	{
		// a group scenario is registered before its participants are added
		const auto vpPlayers = GetPlayers();
		if(vpPlayers.empty())
			return false;

		m_ObjectiveStarted = true;
		if(!m_Objective.Setup(GS(), m_Pos, m_Item, vpPlayers))
		{
			Finish();
			return false;
		}

		GS()->CreatePlayerSpawn(m_Pos, Scenario()->GetClientsMask());
		if(!m_Chat.empty())
		{
			ForEachScenarioPlayer([this](CPlayer* pPlayer)
			{
				GS()->Chat(pPlayer->GetCID(), m_Chat.c_str());
			});
		}

		return true;
	}

	void AnnounceObjective() const
	{
		if(m_Broadcast.empty())
			return;

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameAlert, Server()->TickSpeed(), m_Broadcast.c_str());
		});
	}

	void OnStartImpl() override
	{
		if(!m_Item.IsValid())
			Finish();
	}

	void OnActiveImpl() override
	{
		if(!m_Item.IsValid())
		{
			Finish();
			return;
		}

		if(!m_ObjectiveStarted && !TryStartObjective())
			return;

		m_Objective.RefreshLifetime(Server()->TickSpeed() * g_Config.m_SvDroppedItemLifetime);

		if(Scenario()->IsSecondBoundary())
			AnnounceObjective();

		if(m_Objective.IsCompleted())
			Finish();
	}

	void OnEndImpl() override
	{
		// an aborted step must not leave the objective items on the ground
		m_Objective.Reset();
	}
};

#endif
