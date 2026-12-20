#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PLAYER_ACTIONS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PLAYER_ACTIONS_H

#include <scenarios/base/scenario_base.h>

#include <game/server/player.h>

#include "player_aware.h"

/**
 * @file player_actions.h
 * @brief Components that act on the participants themselves: movement, teleport, resources.
 */

/**
 * @class ScenarioTeleportComponent
 * @brief A component that teleports all participating players to a new position.
 *
 * The teleport happens only when every participant has a character, so a group is not
 * split by a player that is still spawning.
 */
class ScenarioTeleportComponent final : public PlayerAwareComponent
{
	vec2 m_NewPos {};

public:
	explicit ScenarioTeleportComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_NewPos = j.value("position", vec2 {});
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "teleport";

private:
	void OnActiveImpl() override
	{
		bool AllReady = true;
		ForEachScenarioPlayer([&AllReady](CPlayer* pPlayer)
		{
			if(!pPlayer->GetCharacter())
				AllReady = false;
		});

		if(!AllReady)
			return;

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			if(auto* pChr = pPlayer->GetCharacter())
				pChr->ChangePosition(m_NewPos);
		});
		Finish();
	}
};

/**
 * @class ScenarioMovingDisableComponent
 * @brief A component that enables or disables movement for all participants.
 */
class ScenarioMovingDisableComponent final : public PlayerAwareComponent
{
	bool m_State {};

public:
	explicit ScenarioMovingDisableComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_State = j.value("state", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "moving_disable";

private:
	void OnActiveImpl() override
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			if(auto* pChr = pPlayer->GetCharacter(); pChr)
				pChr->MovingDisable(m_State);
		});
		Finish();
	}
};

/**
 * @class ScenarioRestoreResourcesComponent
 * @brief A component that restores health, mana and ammunition of all participants.
 */
class ScenarioRestoreResourcesComponent final : public PlayerAwareComponent
{
	bool m_RestoreHealth {};
	bool m_RestoreMana {};
	bool m_RestoreAmmo {};

public:
	explicit ScenarioRestoreResourcesComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_RestoreHealth = j.value("restore_hp", true);
		m_RestoreMana = j.value("restore_mp", true);
		m_RestoreAmmo = j.value("restore_ammo", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "restore_resources";

private:
	void OnStartImpl() override
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			auto* pChr = pPlayer->GetCharacter();
			if(!pChr)
				return;

			if(m_RestoreHealth)
				pChr->IncreaseHealth(pPlayer->GetMaxHealth());
			if(m_RestoreMana)
				pChr->IncreaseMana(pPlayer->GetMaxMana());
			if(m_RestoreAmmo)
			{
				const int MaxAmmo = 10 + pPlayer->GetTotalAttributeValue(AttributeIdentifier::Ammo);
				for(int Weapon = WEAPON_GUN; Weapon < NUM_WEAPONS; Weapon++)
					pChr->GiveWeapon(Weapon, MaxAmmo);
			}
		});
		Finish();
	}
};

#endif
