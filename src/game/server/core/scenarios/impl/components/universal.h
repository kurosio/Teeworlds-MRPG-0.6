#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_UNIVERSAL_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_UNIVERSAL_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_player.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

/**
 * @file universal.h
 * @brief Components that belong to the single-participant universal scenario (tutorial, quest).
 *
 * The generic components (message, teleport, doors, conditions, objectives) are shared with
 * every other scenario kind and live in their own headers next to this one.
 */

/**
 * @class UniversalConditionItemComponent
 * @brief Waits until the scenario player owns a required amount of an item.
 *
 * JSON fields: item_id (int), required (int), remove (bool), show_progress (bool).
 */
class UniversalConditionItemComponent final : public StepComponent<PlayerScenarioBase>
{
	int m_ItemID { -1 };
	int m_Required {};
	bool m_Remove {};
	bool m_ShowProgress {};

	void AnnounceProgress(const CItem* pItem) const
	{
		GS()->Broadcast(Scenario()->GetClientID(), BroadcastPriority::GameBasicStats, Server()->TickSpeed(),
			"Objective: to get {} ({} of {}).", pItem->Info()->GetName(), pItem->GetValue(), m_Required);
	}

public:
	explicit UniversalConditionItemComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_ItemID = j.value("item_id", -1);
		// omitted required means "at least one": zero used to finish the step instantly
		m_Required = std::max(1, j.value("required", 0));
		m_Remove = j.value("remove", false);
		m_ShowProgress = j.value("show_progress", false);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "universal_condition_item";

private:
	void OnActiveImpl() override
	{
		auto* pPlayer = Scenario()->GetPlayer();
		if(!pPlayer || m_ItemID < 0)
			return;

		auto* pItem = pPlayer->GetItem(m_ItemID);
		if(!pItem)
			return;

		if(m_ShowProgress && Scenario()->IsSecondBoundary())
			AnnounceProgress(pItem);

		if(pItem->GetValue() < m_Required)
			return;

		if(m_Remove)
			pItem->Remove(m_Required);

		Finish();
	}
};

#endif
