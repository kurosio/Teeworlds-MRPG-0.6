#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_DUNGEON_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_DUNGEON_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/impl/scenario_dungeon.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/worldmodes/dungeon/dungeon.h>

#include "player_aware.h"

/**
 * @file dungeon.h
 * @brief Step components that only make sense inside the dungeon mode.
 */

/**
 * @class DungeonDoorControlComponent
 * @brief Creates or removes a door owned by the dungeon scenario.
 *
 * JSON fields: key (string), action (create/remove), position (vec2).
 */
class DungeonDoorControlComponent final : public StepComponent<CDungeonScenario>
{
	enum class EDoorAction { Create, Remove };

	std::string m_Key {};
	vec2 m_Pos {};
	EDoorAction m_Action { EDoorAction::Create };

public:
	explicit DungeonDoorControlComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Key = j.value("key", "");
		m_Pos = j.value("position", vec2 {});
		m_Action = j.value("action", "create") == "remove" ? EDoorAction::Remove : EDoorAction::Create;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dungeon_door_control";

private:
	void OnStartImpl() override
	{
		if(m_Key.empty())
		{
			Finish();
			return;
		}

		if(m_Action == EDoorAction::Create)
			Scenario()->CreateGroupDoor(m_Key, m_Pos);
		else
			Scenario()->RemoveGroupDoor(m_Key);

		Finish();
	}
};

/**
 * @class DungeonActivatePointComponent
 * @brief Capture point: the group (or one member) has to stand in the area for N seconds.
 *
 * JSON fields: position (vec2), entire_group (bool), duration (int seconds), action_text (string).
 */
class DungeonActivatePointComponent final : public PlayerAwareComponent
{
	static constexpr float CAPTURE_RADIUS = 128.f;
	static constexpr int PROGRESS_UPDATES_PER_SECOND = 5;

	vec2 m_Position {};
	bool m_EntireGroup {};
	int m_Duration {};
	int m_TargetTick {};
	int m_ActivationTick {};
	std::string m_Action {};

	static bool IsCapturing(const CPlayer* pPlayer, vec2 Position)
	{
		const auto* pChr = pPlayer ? pPlayer->GetCharacter() : nullptr;
		return pChr && distance(pChr->GetPos(), Position) < CAPTURE_RADIUS;
	}

	template<typename... Args>
	void Broadcast(const char* pFormat, Args&&... args) const
	{
		ForEachScenarioClientID([&](int ClientID)
		{
			GS()->Broadcast(ClientID, BroadcastPriority::TitleInformation, Server()->TickSpeed(), pFormat, std::forward<Args>(args)...);
		});
	}

	void AnnounceCaptureProgress() const
	{
		const int TickSpeed = Server()->TickSpeed();
		const int TicksLeft = m_TargetTick - Server()->Tick();
		const int SecLeft = std::max(0, TicksLeft / TickSpeed);
		const int CentiSecLeft = std::max(0, (TicksLeft % TickSpeed) * 100 / TickSpeed);
		const auto Progress = translate_to_percent(m_TargetTick, Server()->Tick());

		char aTimeFormat[32] {};
		str_format(aTimeFormat, sizeof(aTimeFormat), "%d.%.2ds", SecLeft, CentiSecLeft);
		const std::string ProgressBar = mystd::string::progressBar(100, static_cast<int>(Progress), 10, "\u25B0", "\u25B1");
		Broadcast("{}\n< {~} > {~} - Action", m_Action, aTimeFormat, ProgressBar);
	}

	bool IsConditionMet(const std::vector<CPlayer*>& vpPlayers) const
	{
		if(vpPlayers.empty())
			return false;

		auto IsCapturingPlayer = [this](const CPlayer* pPlayer)
		{
			return IsCapturing(pPlayer, m_Position);
		};

		return m_EntireGroup
			? std::all_of(vpPlayers.begin(), vpPlayers.end(), IsCapturingPlayer)
			: std::any_of(vpPlayers.begin(), vpPlayers.end(), IsCapturingPlayer);
	}

public:
	explicit DungeonActivatePointComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Position = j.value("position", vec2 {});
		m_EntireGroup = j.value("entire_group", false);
		m_Duration = j.value("duration", 0);
		m_Action = j.value("action_text", "Activating Point");
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dungeon_activate_point";

private:
	void OnStartImpl() override
	{
		m_ActivationTick = 0;
	}

	void OnActiveImpl() override
	{
		const int TickSpeed = Server()->TickSpeed();

		if(Scenario()->IsHalfSecondBoundary())
			GS()->CreateHammerHit(m_Position, Scenario()->GetClientsMask());

		const auto vpPlayers = GetPlayers();
		if(!IsConditionMet(vpPlayers))
		{
			// losing the point cancels the capture, the group has to start over
			if(m_ActivationTick != 0)
			{
				m_ActivationTick = 0;
				Broadcast("< Capture interrupted! >");
			}

			return;
		}

		if(m_Duration <= 0)
		{
			Finish();
			return;
		}

		if(m_ActivationTick == 0)
		{
			m_ActivationTick = Server()->Tick();
			m_TargetTick = m_ActivationTick + m_Duration * TickSpeed;
		}

		if(Server()->Tick() >= m_TargetTick)
		{
			Finish();
			return;
		}

		if(Scenario()->IsTickOf(PROGRESS_UPDATES_PER_SECOND))
			AnnounceCaptureProgress();
	}
};

/**
 * @class DungeonCompleteComponent
 * @brief Finishes the dungeon run (the mode awards the group).
 */
class DungeonCompleteComponent final : public StepComponent<CDungeonScenario>
{
public:
	explicit DungeonCompleteComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dungeon_complete";

private:
	void OnStartImpl() override
	{
		if(auto* pController = dynamic_cast<CGameControllerDungeon*>(GS()->m_pController))
			pController->FinishDungeon();

		Finish();
	}
};

#endif
