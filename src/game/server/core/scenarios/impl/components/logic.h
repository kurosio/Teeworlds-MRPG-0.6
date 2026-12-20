#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_LOGIC_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_LOGIC_H

#include <scenarios/base/scenario_base.h>

#include <game/server/core/tools/event_listener.h>
#include <game/server/player.h>

#include "player_aware.h"

/**
 * @file logic.h
 * @brief Control-flow components: random branching and the chat code gate.
 */

/**
 * @class ScenarioBranchRandomComponent
 * @brief Random branch node (blueprint-style branch with chance).
 *
 * JSON fields:
 * @param chance_percent (int): chance [0..100] to take true_step_id.
 * @param true_step_id (string): step id when random check passes.
 * @param false_step_id (string): step id when random check fails.
 */
class ScenarioBranchRandomComponent final : public PlayerAwareComponent
{
	int m_ChancePercent {};
	StepId m_TrueStepId {};
	StepId m_FalseStepId {};

public:
	explicit ScenarioBranchRandomComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_ChancePercent = clamp(j.value("chance_percent", 50), 0, 100);
		m_TrueStepId = j.value("true_step_id", StepId {});
		m_FalseStepId = j.value("false_step_id", StepId {});
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "branch_random";

private:
	void OnStartImpl() override
	{
		// one roll of the shared RNG instead of a modulo of rand()
		const bool Passed = random_float(100.0f) < static_cast<float>(m_ChancePercent);
		m_NextStepId = Passed ? m_TrueStepId : m_FalseStepId;
		Finish();
	}
};

/**
 * @class ScenarioUseChatComponent
 * @brief A component that requires players to write a specific message in chat to complete the scenario.
 *
 * JSON fields:
 * @param code (string): the exact chat message to write.
 * @param hidden (bool): do not show the objective in the broadcast (default true).
 */
class ScenarioUseChatComponent final : public PlayerAwareComponent, public IEventListener
{
	ScopedEventListener m_ListenerScope {};
	std::string m_ChatCode {};
	bool m_Hidden {};

public:
	explicit ScenarioUseChatComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_ChatCode = j.value("code", "");
		m_Hidden = j.value("hidden", true);
		m_ListenerScope.Init(this, IEventListener::PlayerChat);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "use_chat_code";

private:
	void OnStartImpl() override
	{
		m_ListenerScope.Register();
	}

	void OnActiveImpl() override
	{
		if(m_Hidden || !Scenario()->IsSecondBoundary())
			return;

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameAlert, Server()->TickSpeed(),
				"Objective: Write in the chat '{}'", m_ChatCode);
		});
	}

	void OnPlayerChat(CPlayer* pFrom, const char* pMessage) override
	{
		if(!pFrom || std::string_view(pMessage) != m_ChatCode)
			return;

		// the author has to be a participant: no player list is built for that check
		if(Scenario()->IsParticipant(pFrom->GetCID()))
			Finish();
	}

	void OnEndImpl() override
	{
		m_ListenerScope.Unregister();
	}
};

#endif
