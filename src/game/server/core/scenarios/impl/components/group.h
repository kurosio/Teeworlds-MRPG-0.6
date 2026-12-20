#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_GROUP_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_GROUP_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_group.h>

#include "player_aware.h"

/**
 * @file group.h
 * @brief Components that configure a group scenario (flags, lives, group spawn).
 *
 * They are typed on GroupScenarioBase, so the registry rejects them in a single-player
 * scenario with a log line instead of a silent no-op (the old dynamic_cast flavour).
 */

/**
 * @class ScenarioGroupFlagsComponent
 * @brief Enables or disables group interaction rules (damage, collision, hooking, pvp).
 *
 * JSON fields: disable_group_damage, disable_group_collision, disable_group_hooking,
 * disable_group_pvp.
 */
class ScenarioGroupFlagsComponent final : public StepComponent<GroupScenarioBase>
{
	int m_FlagsToApply { GroupScenarioBase::SCENARIOFLAG_NONE };

public:
	explicit ScenarioGroupFlagsComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		if(j.value("disable_group_damage", false))
			m_FlagsToApply |= GroupScenarioBase::SCENARIOFLAG_DISABLE_GROUP_DAMAGE;
		if(j.value("disable_group_collision", false))
			m_FlagsToApply |= GroupScenarioBase::SCENARIOFLAG_DISABLE_GROUP_COLLISION;
		if(j.value("disable_group_hooking", false))
			m_FlagsToApply |= GroupScenarioBase::SCENARIOFLAG_DISABLE_GROUP_HOOKING;
		if(j.value("disable_group_pvp", false))
			m_FlagsToApply |= GroupScenarioBase::SCENARIOFLAG_DISABLE_GROUP_PVP;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "set_group_flags";

private:
	void OnStartImpl() override
	{
		Scenario()->SetScenarioFlags(m_FlagsToApply);
		Finish();
	}
};

/**
 * @class ScenarioGroupLivesComponent
 * @brief Sets, adds or subtracts the group lives.
 *
 * JSON fields: action (set/add/sub), value (int). Not final on purpose: the world scenario
 * exposes the same behaviour under its legacy name (see components/world.h).
 */
class ScenarioGroupLivesComponent : public StepComponent<GroupScenarioBase>
{
	enum class EAction { Set, Add, Subtract };

	EAction m_Action { EAction::Set };
	int m_Value {};

public:
	explicit ScenarioGroupLivesComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		const auto Action = j.value("action", "set");
		m_Value = j.value("value", 0);
		if(Action == "add")
			m_Action = EAction::Add;
		else if(Action == "sub" || Action == "subtract")
			m_Action = EAction::Subtract;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "set_group_lives";

private:
	void OnStartImpl() override
	{
		switch(m_Action)
		{
			case EAction::Set: Scenario()->SetGroupLives(m_Value); break;
			case EAction::Add: Scenario()->AddGroupLives(m_Value); break;
			case EAction::Subtract: Scenario()->AddGroupLives(-m_Value); break;
		}
		Finish();
	}
};

/**
 * @class ScenarioGroupSpawnComponent
 * @brief Sets the group respawn point or resets it.
 *
 * JSON fields: position (vec2), enable_spawn (bool).
 */
class ScenarioGroupSpawnComponent final : public StepComponent<GroupScenarioBase>
{
	bool m_EnableSpawn {};
	vec2 m_GroupSpawnPos {};

public:
	explicit ScenarioGroupSpawnComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_GroupSpawnPos = j.value("position", vec2 {});
		m_EnableSpawn = j.value("enable_spawn", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "set_group_spawn";

private:
	void OnStartImpl() override
	{
		if(m_EnableSpawn)
			Scenario()->SetGroupSpawnPos(m_GroupSpawnPos);
		else
			Scenario()->ResetGroupSpawnPos();

		Finish();
	}
};

#endif
