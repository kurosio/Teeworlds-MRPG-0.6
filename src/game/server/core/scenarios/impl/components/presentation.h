#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PRESENTATION_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_PRESENTATION_H

#include <scenarios/base/scenario_base.h>

#include <game/server/player.h>

#include "player_aware.h"

/**
 * @file presentation.h
 * @brief Components that show something to the participants: messages, camera, emotes,
 * waits and pauses. They never depend on the scenario kind.
 */

/**
 * @class ScenarioMessageComponent
 * @brief A component responsible for sending messages to scenario participants.
 *
 * It can deliver both standard in-game chat messages and on-screen "broadcast" messages.
 * The component is configured via a JSON object with the following fields:
 * @param mode (string): Determines where the message is sent. Can be "chat", "broadcast", or "full".
 * @param text (string): The content of the message to be sent.
 *
 * The component executes its logic immediately upon starting and then finishes.
 */
class ScenarioMessageComponent final : public PlayerAwareComponent
{
	std::string m_Broadcast {};
	std::string m_Chat {};

public:
	explicit ScenarioMessageComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		const auto Mode = j.value("mode", "");
		if(Mode == "broadcast" || Mode == "full")
			m_Broadcast = j.value("text", "");
		if(Mode == "chat" || Mode == "full")
			m_Chat = j.value("text", "");
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "message";

private:
	void OnStartImpl() override
	{
		const int Time = std::max(GetExecutionTimeTick(), Server()->TickSpeed());
		ForEachScenarioPlayer([this, Time](CPlayer* pPlayer)
		{
			if(!m_Chat.empty())
				GS()->Chat(pPlayer->GetCID(), m_Chat.c_str());

			if(!m_Broadcast.empty())
				GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::TitleInformation, Time, m_Broadcast.c_str());
		});
		Finish();
	}
};

/**
 * @class ScenarioFollowCameraComponent
 * @brief A component that locks the camera of all participating players onto a specific world position.
 */
class ScenarioFollowCameraComponent final : public PlayerAwareComponent
{
	vec2 m_Pos {};
	bool m_Smooth {};

public:
	explicit ScenarioFollowCameraComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Pos = j.value("position", vec2 {});
		m_Smooth = j.value("smooth", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "follow_camera";

private:
	void OnActiveImpl() override
	{
		if(GetExecutionTimeTick() <= 0)
		{
			Finish();
			return;
		}

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			pPlayer->LockedView().ViewLock(m_Pos, m_Smooth);
		});
	}

	void OnEndImpl() override
	{
		ForEachScenarioPlayer([](CPlayer* pPlayer)
		{
			pPlayer->LockedView().Reset();
		});
	}
};

/**
 * @class ScenarioWaitComponent
 * @brief A simple component that pauses a scenario's progression for a specified duration.
 */
class ScenarioWaitComponent final : public PlayerAwareComponent
{
	int m_Duration {};
	int64_t m_TargetTick {};

public:
	explicit ScenarioWaitComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Duration = j.value("duration", 0);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "wait";

private:
	void OnStartImpl() override
	{
		m_TargetTick = int64_t(Server()->Tick()) + int64_t(Server()->TickSpeed()) * m_Duration;
	}

	void OnActiveImpl() override
	{
		if(m_Duration <= 0 || Server()->Tick() >= m_TargetTick)
			Finish();
	}
};

/**
 * @class ScenarioEmoteComponent
 * @brief A component that plays an emote and optional emoticon for all participants.
 */
class ScenarioEmoteComponent final : public PlayerAwareComponent
{
	int m_EmoteType {};
	int m_EmoticonType {};

public:
	explicit ScenarioEmoteComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_EmoteType = j.value("emote_type", (int)EMOTE_NORMAL);
		m_EmoticonType = j.value("emoticon_type", -1);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "emote";

private:
	void OnStartImpl() override
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			// both the emote and the emoticon need a live character, as before
			auto* pChr = pPlayer->GetCharacter();
			if(!pChr)
				return;

			pChr->SetEmote(m_EmoteType, 1, false);
			if(m_EmoticonType >= 0)
				GS()->SendEmoticon(pPlayer->GetCID(), m_EmoticonType);
		});
		Finish();
	}
};

#endif
