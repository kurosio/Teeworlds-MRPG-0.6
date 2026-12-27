#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CONDITIONS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CONDITIONS_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_player.h>

#include <game/server/core/tools/event_listener.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/playerbot.h>

#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <string>

#include "base.h"
#include <game/server/core/scenarios/entities/world_objective.h>

/**
 * @file conditions.h
 * @brief Components that wait: they watch the players and decide whether the step continues.
 *
 * The step stays active while they are not satisfied; `Finish()` or `m_NextStepId` is the only
 * thing that moves the scenario forward. Timers, conditions with branches and gates (chat,
 * items) are all "wait for something" components, so they share this file.
 *
 * A component that owns a goal in the world (markers, item drops, mob waves) belongs to
 * objectives.h; one that acts and ends immediately belongs to actions.h; the bases are in
 * base.h.
 */

// -------------------------------------------------------
// Timers
// -------------------------------------------------------

/**
 * @class ScenarioWaitComponent
 * @brief A simple component that pauses a scenario's progression for a specified duration.
 */
class ScenarioWaitComponent final : public PlayerAwareComponent
{
	ScenarioNumberField m_Duration {};
	int64_t m_TargetTick {};

public:
	explicit ScenarioWaitComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Duration = ParseNumberField(j, "duration", 0);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "wait";

private:
	void OnStartImpl() override
	{
		const int Duration = EvalNumberField(m_Duration);
		m_TargetTick = Duration > 0 && Server() ? Deadline(Server()->Tick(), Server()->TickSpeed(), Duration) : 0;
	}

	void OnActiveImpl() override
	{
		if(!m_TargetTick || !Server() || Server()->Tick() >= m_TargetTick)
			Finish();
	}
};

// -------------------------------------------------------
// Conditions
// -------------------------------------------------------

/**
 * @brief Quest state a gate can wait for (`dynamic_condition` with `condition_type: quest_state`).
 */
enum class EQuestConditionState
{
	Accepted,
	Finished,
	StepFinished,
};

//! Parses the JSON `quest_state` / `condition` value; unknown values mean "accepted".
inline EQuestConditionState ParseQuestConditionState(const std::string& State)
{
	if(State == "finished")
		return EQuestConditionState::Finished;
	if(State == "step_finished")
		return EQuestConditionState::StepFinished;
	return EQuestConditionState::Accepted;
}

/**
 * @brief Whether the player's quest is in the wanted state.
 * @param Step step the quest has to be past for EQuestConditionState::StepFinished.
 */
inline bool IsQuestInState(const CPlayer* pPlayer, int QuestID, EQuestConditionState State, int Step)
{
	const auto* pQuest = (pPlayer && QuestID > 0) ? pPlayer->GetQuest(QuestID) : nullptr;
	if(!pQuest)
		return false;

	switch(State)
	{
		case EQuestConditionState::Accepted: return pQuest->IsAccepted();
		case EQuestConditionState::Finished: return pQuest->IsCompleted();
		case EQuestConditionState::StepFinished: return pQuest->GetStepPos() > Step;
	}
	return false;
}

/**
 * @class ScenarioDynamicConditionComponent
 * @brief Step gate: compares a scenario counter (players, alive players, items, quest).
 *
 * JSON fields:
 * @param condition_type (string): players_count, alive_players_count, item_count, quest_state.
 * @param compare (string): ==, !=, >=, <=, >, <.
 * @param value (int): right-hand value for numeric conditions.
 * @param item_id (int): item id for item_count.
 * @param item_scope (string): total sums the group, `any_player` (default) checks each player;
 *        the legacy `all_players` means the same with `entire_group: true`.
 * @param quest_id (int), quest_state (string), step (int): quest condition fields.
 * @param entire_group (bool): `true` — every participant has to pass, `false` — one is enough.
 *        Shared by every participant check of the component (items, quest, zone), see
 *        PlayerAwareComponent::MatchesParticipants().
 * @param invert (bool): invert final result.
 *
 * The legacy `quest_condition` name is an alias of this gate with `condition_type: quest_state`
 * (see ComponentRegistry::Aliases()), so the old blueprints keep the meaning they were written
 * with and no second implementation can drift away from this one.
 *
 * Dynamic branching (optional, see ConditionBranchComponent):
 * @param pass_step_id (string): jump here when the condition is satisfied.
 * @param timeout (int seconds): give up after N seconds (0 = wait forever).
 * @param fail_step_id (string): jump here on false, after timeout if configured.
 */
class ScenarioDynamicConditionComponent : public ConditionBranchComponent
{
	enum class EConditionType
	{
		PlayersCount,
		AlivePlayersCount,
		ItemCount,
		QuestState,
	};

	enum class ECompare
	{
		Equal,
		NotEqual,
		Greater,
		GreaterOrEqual,
		Less,
		LessOrEqual,
	};

	enum class EItemScope
	{
		//! Each participant is compared on his own; who has to pass is `entire_group`.
		PerPlayer,
		//! The whole group is compared by its total.
		Total,
	};

	EConditionType m_ConditionType { EConditionType::PlayersCount };
	ECompare m_Compare { ECompare::GreaterOrEqual };
	EItemScope m_ItemScope { EItemScope::PerPlayer };
	EQuestConditionState m_QuestState { EQuestConditionState::Accepted };
	int m_Value { 1 };
	int m_ItemID { 0 };
	int m_QuestID { -1 };
	int m_Step { 0 };
	bool m_Invert { false };
	bool m_ShowProgress { true };

	static EConditionType ParseConditionType(const std::string& Type)
	{
		if(Type == "alive_players_count")
			return EConditionType::AlivePlayersCount;
		if(Type == "item_count")
			return EConditionType::ItemCount;
		if(Type == "quest_state")
			return EConditionType::QuestState;
		if(Type == "players_count")
			return EConditionType::PlayersCount;
		throw std::invalid_argument("unknown condition_type '" + Type + "'");
	}

	static ECompare ParseCompare(const std::string& Compare)
	{
		if(Compare == "!=")
			return ECompare::NotEqual;
		if(Compare == ">")
			return ECompare::Greater;
		if(Compare == "<")
			return ECompare::Less;
		if(Compare == "<=")
			return ECompare::LessOrEqual;
		if(Compare == "==" || Compare == "=")
			return ECompare::Equal;
		if(Compare == ">=")
			return ECompare::GreaterOrEqual;
		throw std::invalid_argument("unknown compare '" + Compare + "'");
	}

	//! Reads the scope; the legacy `all_players` is "per player, everybody", i.e. entire_group.
	static EItemScope ParseItemScope(const std::string& Scope, bool& EntireGroup)
	{
		if(Scope == "all_players")
		{
			EntireGroup = true;
			return EItemScope::PerPlayer;
		}
		if(Scope == "total")
			return EItemScope::Total;
		if(Scope == "any_player")
			return EItemScope::PerPlayer;
		throw std::invalid_argument("unknown item_scope '" + Scope + "'");
	}

	bool CompareInt(int Left, int Right) const
	{
		switch(m_Compare)
		{
			case ECompare::Equal: return Left == Right;
			case ECompare::NotEqual: return Left != Right;
			case ECompare::Greater: return Left > Right;
			case ECompare::GreaterOrEqual: return Left >= Right;
			case ECompare::Less: return Left < Right;
			case ECompare::LessOrEqual: return Left <= Right;
		}
		return false;
	}

	int GetPlayerItemCount(CPlayer* pPlayer) const
	{
		if(!pPlayer || m_ItemID <= 0)
			return 0;

		const auto* pItem = pPlayer->GetItem(m_ItemID);
		return pItem ? pItem->GetValue() : 0;
	}

	bool EvaluatePlayers(const ScenarioParticipants& Participants) const
	{
		return CompareInt(Participants.Count(), m_Value);
	}

	bool EvaluateAlivePlayers(const ScenarioParticipants& Participants) const
	{
		return CompareInt(Participants.CountIf([](CPlayer* pPlayer)
		{
			const auto* pChr = pPlayer ? pPlayer->GetCharacter() : nullptr;
			return pChr && pChr->IsAlive();
		}), m_Value);
	}

	bool EvaluateItems(const ScenarioParticipants& Participants) const
	{
		if(m_ItemID <= 0 || !CItemDescription::Data().contains(m_ItemID) || Participants.Empty())
			return false;

		if(m_ItemScope == EItemScope::Total)
		{
			int64_t Total = 0;
			Participants.ForEach([this, &Total](CPlayer* pPlayer)
			{
				Total += GetPlayerItemCount(pPlayer);
			});

			return CompareInt(static_cast<int>(std::clamp<int64_t>(Total, INT32_MIN, INT32_MAX)), m_Value);
		}

		auto HasRequiredItems = [this](CPlayer* pPlayer)
		{
			return CompareInt(GetPlayerItemCount(pPlayer), m_Value);
		};

		return MatchesParticipants(Participants, HasRequiredItems);
	}

	bool EvaluateQuests(const ScenarioParticipants& Participants) const
	{
		if(m_QuestID <= 0)
			return false;

		return MatchesParticipants(Participants, [this](CPlayer* pPlayer)
		{
			return IsQuestInState(pPlayer, m_QuestID, m_QuestState, m_Step);
		});
	}

protected:
	bool EvaluateCondition(const ScenarioParticipants& Participants) const override
	{
		bool Result = false;
		switch(m_ConditionType)
		{
			case EConditionType::PlayersCount: Result = EvaluatePlayers(Participants); break;
			case EConditionType::AlivePlayersCount: Result = EvaluateAlivePlayers(Participants); break;
			case EConditionType::ItemCount: Result = EvaluateItems(Participants); break;
			case EConditionType::QuestState: Result = EvaluateQuests(Participants); break;
		}

		return m_Invert ? !Result : Result;
	}

public:
	explicit ScenarioDynamicConditionComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		InitBranchFields(j);
		m_ConditionType = ParseConditionType(j.value("condition_type", "players_count"));
		m_Compare = ParseCompare(j.value("compare", ">="));
		m_ItemScope = ParseItemScope(j.value("item_scope", "any_player"), m_EntireGroup);
		m_QuestState = ParseQuestConditionState(j.value("quest_state", j.value("condition", "accepted")));
		m_Value = j.value("value", j.value("required", 1));
		m_ItemID = j.value("item_id", 0);
		m_QuestID = j.value("quest_id", -1);
		m_Step = j.value("step", 0);
		m_Invert = j.value("invert", false);
		m_ShowProgress = j.value("show_progress", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dynamic_condition";

private:
	void OnActiveImpl() override
	{
		const auto Participants = GetParticipants();

		if(Participants.Empty() && m_ConditionType != EConditionType::PlayersCount && m_ConditionType != EConditionType::AlivePlayersCount)
			return;

		if(TickBranch(Participants))
			return;

		if(!m_ShowProgress || !Scenario()->IsSecondBoundary())
			return;
		if(m_ConditionType == EConditionType::ItemCount && m_ItemScope != EItemScope::Total && !m_Invert)
			BroadcastObjective("Condition waiting ({})", ParticipantProgress(Participants, [this](CPlayer* pPlayer)
			{
				return CompareInt(GetPlayerItemCount(pPlayer), m_Value);
			}, m_EntireGroup));
		else if(m_ConditionType == EConditionType::QuestState && !m_Invert)
			BroadcastObjective("Condition waiting ({})", ParticipantProgress(Participants, [this](CPlayer* pPlayer)
			{
				return IsQuestInState(pPlayer, m_QuestID, m_QuestState, m_Step);
			}, m_EntireGroup));
		else
			BroadcastObjective("Objective: condition is not met yet.");
	}
};

/**
 * @class ScenarioMovementConditionComponent
 * @brief A conditional component that finishes only when participants have moved to a designated area.
 *
 * JSON fields:
 * @param position (vec2): The center of the target destination area.
 * @param entire_group (bool): wait for ALL players (true) or ANY player (false).
 *
 * Dynamic branching (optional): pass_step_id, timeout, fail_step_id.
 */
class ScenarioMovementConditionComponent final : public ConditionBranchComponent
{
	static constexpr float ANY_PLAYER_RADIUS = 128.f;
	static constexpr float ENTIRE_GROUP_RADIUS = 256.f;

	vec2 m_Position {};
	CWorldObjective m_Marker;

	float GetZoneRadius() const
	{
		return m_EntireGroup ? ENTIRE_GROUP_RADIUS : ANY_PLAYER_RADIUS;
	}

	//! "1 of 3 in the zone" line; the time left is appended by the gate base.
	void AnnounceProgress(const ScenarioParticipants& Participants) const
	{
		if(!m_EntireGroup)
		{
			BroadcastObjective("Move to the marked area.");
			return;
		}

		BroadcastObjective("Move to the marked area ({}).", ParticipantProgress(Participants, [this](CPlayer* pPlayer)
		{
			return IsCharacterNear(pPlayer, m_Position, GetZoneRadius());
		}, true));
	}

public:
	explicit ScenarioMovementConditionComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		InitBranchFields(j);
		m_Position = j.value("position", vec2 {});
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "condition_movement";

protected:
	void OnBranchStarted() override
	{
		m_Marker.SetupArea(GS(), Scenario()->GetObjectiveOwnerID(), Scenario()->GetClientsMask(),
			m_Position, GetZoneRadius());
	}

	bool EvaluateCondition(const ScenarioParticipants& Participants) const override
	{
		const float Radius = GetZoneRadius();
		return MatchesParticipants(Participants, [this, Radius](CPlayer* pPlayer)
		{
			return IsCharacterNear(pPlayer, m_Position, Radius);
		});
	}

private:
	void OnActiveImpl() override
	{
		// Refresh the audience even when the last participant leaves. Keeping an old mask can
		// expose this scenario's marker to a later player that reuses the same client slot.
		m_Marker.Update(Scenario()->GetClientsMask(), m_Position, 0.f);

		const auto Participants = GetParticipants();
		if(Participants.Empty())
			return;

		if(TickBranch(Participants))
			return;

		if(Scenario()->IsSecondBoundary())
			AnnounceProgress(Participants);
	}

	void OnEndImpl() override { m_Marker.Reset(); }
};

// -------------------------------------------------------
// Gates
// -------------------------------------------------------

/**
 * @class ScenarioBranchRandomComponent
 * @brief Random branch node (blueprint-style branch with chance).
 *
 * JSON fields:
 * @param chance_percent (integer or expression): chance [0..100] to take true_step_id.
 * @param true_step_id (string): step id when random check passes.
 * @param false_step_id (string): step id when random check fails.
 */
class ScenarioBranchRandomComponent final : public PlayerAwareComponent
{
	ScenarioNumberField m_ChancePercent {};
	StepId m_TrueStepId {};
	StepId m_FalseStepId {};

public:
	explicit ScenarioBranchRandomComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		// Preserve the original conversion for numeric JSON probabilities.
		if(j.contains("chance_percent") && j.at("chance_percent").is_number())
			m_ChancePercent = j.at("chance_percent").get<int>();
		else
			m_ChancePercent = ParseNumberField(j, "chance_percent", 50);
		m_TrueStepId = j.value("true_step_id", StepId {});
		m_FalseStepId = j.value("false_step_id", StepId {});
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "branch_random";

private:
	void OnStartImpl() override
	{
		// one roll of the shared RNG instead of a modulo of rand()
		const int Chance = clamp(EvalNumberField(m_ChancePercent), 0, 100);
		const bool Passed = Chance == 100 || random_float(100.0f) < static_cast<float>(Chance);
		const auto& Target = Passed ? m_TrueStepId : m_FalseStepId;
		FinishBranch(Target);
	}
};

//! A dedicated decision samples the counter once, before later sequential actions.
class ScenarioBranchVariable final : public StepComponent
{
public:
	static constexpr std::string_view Name = "branch_variable";
	explicit ScenarioBranchVariable(const nlohmann::json& j)
	{
		if(!j.contains("route_variable"))
			throw std::invalid_argument("route_variable");
		InitCommonFields(j);
	}

private:
	void OnStartImpl() override { FinishVariableBranch(); }
};

//! Both chat objectives collect replies per answer for the current visit.
class ChatObjectiveComponent : public TimedObjectiveComponent, public IEventListener
{
	ScopedEventListener m_ListenerScope {};
	bool m_Hidden;

protected:
	ChatObjectiveComponent(const nlohmann::json& j, bool HiddenDefault)
		: m_Hidden(j.value("hidden", HiddenDefault))
	{
		InitObjectiveFields(j);
		m_ListenerScope.Init(this, IEventListener::PlayerChat);
	}

	bool RecordReply(std::set<int>& Replies, int ClientId)
	{
		Replies.insert(ClientId);
		return MatchesParticipants([&Replies](CPlayer* pPlayer) { return Replies.contains(pPlayer->GetCID()); });
	}

private:
	virtual void ResetReplies() = 0;
	virtual void ShowPrompt() = 0;
	virtual void HandleReply(int ClientId, std::string_view Message) = 0;
	virtual void AfterRepliesReset() { }
	virtual void TickReplies() { }

	void StartObjective() final
	{
		ResetReplies();
		AfterRepliesReset();
		m_ListenerScope.Register();
	}

	void TickObjective() final
	{
		TickReplies();
		if(!m_Finished && !m_Hidden && Scenario()->IsSecondBoundary())
			ShowPrompt();
	}

	void OnPlayerChat(CPlayer* pFrom, const char* pMessage) final
	{
		if(!m_Finished && pFrom && pMessage && Scenario()->IsParticipant(pFrom->GetCID()))
			HandleReply(pFrom->GetCID(), pMessage);
	}

	void OnEndImpl() final
	{
		m_ListenerScope.Unregister();
	}
};

/**
 * @class ScenarioUseChatComponent
 * @brief A component that requires players to write a specific message in chat.
 *
 * `entire_group` decides who has to write it: `false` (default) — the first participant is
 * enough, `true` — every participant has to write the code before the step passes.
 *
 * JSON fields:
 * @param code (string): the exact chat message to write.
 * @param hidden (bool): do not show the objective in the broadcast (default true).
 * @param entire_group (bool): one participant or all of them.
 */
class ScenarioUseChatComponent final : public ChatObjectiveComponent
{
	std::string m_ChatCode {};
	//! Participants that already wrote the code; only `entire_group` needs more than the first one.
	std::set<int> m_vWritten {};

public:
	explicit ScenarioUseChatComponent(const nlohmann::json& j)
		: ChatObjectiveComponent(j, true)
	{
		m_ChatCode = j.value("code", "");
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "use_chat_code";

private:
	void ResetReplies() override
	{
		m_vWritten.clear();
	}

	void ShowPrompt() override
	{
		if(m_EntireGroup)
		{
			const auto Participants = GetParticipants();
			const auto Written = Participants.CountIf([this](CPlayer* pPlayer) { return m_vWritten.contains(pPlayer->GetCID()); });
			BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Type '{}' in chat ({}/{}).", m_ChatCode, Written, Participants.Count());
		}
		else
			BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Type '{}' in chat.", m_ChatCode);
	}

	void HandleReply(int ClientId, std::string_view Message) override
	{
		if(Message == m_ChatCode && RecordReply(m_vWritten, ClientId))
			FinishObjective();
	}
};

/**
 * @class ScenarioChoiceComponent
 * @brief A step gate that asks the participants to pick one of 2–4 options in chat.
 *
 * The component broadcasts the options (numbered) and waits for a participant to type a
 * label (or the option's number). On a match it stores the option's value into a variable
 * and jumps to the option's step, so a choice replaces a chain of `check` + `branch_variable`
 * steps with one component.
 *
 * JSON fields:
 * @param options (array, 2..4): each option is `{label, variable, value, step_id}`:
 *   `label` — chat text the participant types (or the 1-based number),
 *   `variable` — variable the option's `value` is stored into,
 *   `value` — integer stored into the variable,
 *   `step_id` — step to jump to when this option is picked,
 *   `when` — optional expression evaluated once per visit. Keep at least one option
 *   unconditional. Unavailable options retain their numbers but cannot be selected.
 * @param entire_group (bool): false (default) — the first participant to type an option
 *   picks it; true — every participant has to type the same option.
 * @param hidden (bool): do not show the options in the broadcast (default false).
 * @param timeout / fail_step_id: optional give-up timer (see TimedObjectiveComponent).
 *
 * A `check` component in the same step (sequential mode) gates the choice: the step only
 * reaches the choice once the check passes.
 */
class ScenarioChoiceComponent final : public ChatObjectiveComponent
{
	struct Option
	{
		std::string m_Label;
		std::string m_Variable;
		int m_Value {};
		StepId m_StepId {};
		std::optional<CScenarioExpr> m_When;
		bool m_Available {};
	};
	std::vector<Option> m_vOptions;
	//! Participants that typed each option; only `entire_group` needs more than the first one.
	std::vector<std::set<int>> m_vTyped;
	enum class ETie { First, Random, Fail };
	ETie m_Tie { ETie::First };
	bool m_Vote {}, m_Voting {};
	ScenarioBallot m_Ballot;

	std::array<int, 4> VoteCounts() const
	{
		return m_Ballot.Count([this](int ID, unsigned Revision) { return Scenario()->IsVoteEligible(ID, Revision); });
	}

	void Choose(int Index)
	{
		const auto& Option = m_vOptions[Index];
		Scenario()->SetVariable(Option.m_Variable, Option.m_Value);
		FinishBranch(Option.m_StepId);
	}

public:
	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "choice";

	explicit ScenarioChoiceComponent(const nlohmann::json& j)
		: ChatObjectiveComponent(j, false)
	{
		const auto Mode = j.value("mode", m_EntireGroup ? "all" : "first");
		if(Mode != "first" && Mode != "all" && Mode != "vote")
			throw std::invalid_argument("invalid choice mode");
		m_EntireGroup = Mode == "all";
		m_Vote = Mode == "vote";
		const auto Tie = j.value("tie_break", "first");
		if(Tie == "random")
			m_Tie = ETie::Random;
		else if(Tie == "fail_step")
			m_Tie = ETie::Fail;
		else if(Tie != "first")
			throw std::invalid_argument("invalid choice tie_break");
		if(m_Vote && (!std::holds_alternative<int>(m_Timeout) || std::get<int>(m_Timeout) < 5 ||
			(m_Tie == ETie::Fail && m_FailStepId.empty())))
			throw std::invalid_argument("choice vote needs an integer timeout of at least five seconds and a route for fail_step");

		const auto Options = j.find("options");
		if(Options == j.end() || !Options->is_array())
			throw std::invalid_argument("options must be an array");
		bool HasUnconditional = false;
		for(const auto& OptionJson : *Options)
		{
			if(!OptionJson.is_object())
				throw std::invalid_argument("each choice option must be an object");
			Option Option {};
			Option.m_Label = OptionJson.value("label", "");
			Option.m_Variable = OptionJson.value("variable", "");
			Option.m_Value = OptionJson.value("value", 0);
			Option.m_StepId = OptionJson.value("step_id", StepId {});
			if(Option.m_Label.empty() || Option.m_Variable.empty() || Option.m_StepId.empty())
				throw std::invalid_argument("each choice option needs label, variable and step_id");
			const std::string When = OptionJson.value("when", "");
			if(When.empty())
				HasUnconditional = true;
			else
			{
				std::string Error;
				Option.m_When = CScenarioExpr::Parse(When, &Error);
				if(!Option.m_When)
					throw std::invalid_argument("choice option when: " + Error);
			}
			m_vOptions.push_back(std::move(Option));
		}
		if(m_vOptions.size() < 2 || m_vOptions.size() > 4)
			throw std::invalid_argument("choice needs between 2 and 4 options");

		if(!HasUnconditional)
			throw std::invalid_argument("choice needs an unconditional option");
	}

private:
	//! Index of the option a message picks: its 1-based number or its exact label.
	int OptionIndexFor(std::string_view Message) const
	{
		for(size_t i = 0; i < m_vOptions.size(); ++i)
		{
			if(!m_vOptions[i].m_Available)
				continue;
			if(Message == std::to_string(i + 1) || Message == m_vOptions[i].m_Label)
				return static_cast<int>(i);
		}
		return -1;
	}

	void ResetReplies() override
	{
		for(auto& Item : m_vOptions)
			Item.m_Available = !Item.m_When || Item.m_When->Eval(*Scenario()) != 0;
		m_vTyped.assign(m_vOptions.size(), {});
		m_Ballot.Clear();
	}

	void AfterRepliesReset() override
	{
		m_Voting = m_Vote && Scenario()->GetParticipantCount() > 1;
		if(m_Voting)
			StartBranchTimer();
	}

	void TickReplies() override
	{
		if(!m_Voting || !BranchTimeoutElapsed())
			return;

		const auto Counts = VoteCounts();
		std::array<int, 4> Candidates {};
		int Count = 0;
		int Best = -1;
		for(size_t i = 0; i < m_vOptions.size(); ++i)
		{
			if(!m_vOptions[i].m_Available || Counts[i] < Best)
				continue;
			if(Counts[i] > Best)
			{
				Best = Counts[i];
				Count = 0;
			}
			Candidates[Count++] = i;
		}
		if((Best == 0 || Count > 1) && m_Tie == ETie::Fail)
			FinishBranchFailed();
		else
			Choose(Candidates[m_Tie == ETie::Random ? Scenario()->Random(0, Count - 1) : 0]);
	}

	void ShowPrompt() override
	{
		const auto Counts = VoteCounts();
		std::string Options;
		for(size_t i = 0; i < m_vOptions.size(); ++i)
		{
			if(!m_vOptions[i].m_Available)
				continue;
			if(!Options.empty())
				Options.append(" / ");
			Options.append(std::to_string(i + 1));
			Options.append(") ");
			Options.append(m_vOptions[i].m_Label);
			if(m_Voting)
				Options.append(" (" + std::to_string(Counts[i]) + ")");
			else if(m_EntireGroup)
				Options.append(" (" + std::to_string(GetParticipants().CountIf([&](CPlayer* pPlayer)
				{
					return m_vTyped[i].contains(pPlayer->GetCID());
				})) + "/" + std::to_string(GetParticipants().Count()) + ")");
		}
		BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Choose: {}", Options);
	}

	void HandleReply(int ClientId, std::string_view Message) override
	{
		const int Index = OptionIndexFor(Message);
		if(Index < 0)
			return;
		if(m_Voting)
		{
			if(!BranchTimeoutElapsed() && Scenario()->IsParticipantActive(ClientId))
				m_Ballot.Cast(ClientId, Index, Scenario()->ParticipantRevision(ClientId));
		}
		else if(RecordReply(m_vTyped[Index], ClientId))
			Choose(Index);
	}
};

/**
 * @class ItemConditionComponent
 * @brief Waits until the participants own a required amount of an item.
 *
 * `entire_group` decides who has to own it: `true` — every participant, `false` — one of them.
 * A blueprint without the field keeps the historical meaning of this type (`everybody`).
 *
 * For a single player that is exactly "the player has the item"; in a dungeon or a world the
 * same component waits for the whole group, so the blueprint does not care which kind it runs
 * in. With `remove` the items are taken from the participants that have them.
 *
 * JSON fields: item_id (int), required (int), remove (bool), show_progress (bool).
 */
class ItemConditionComponent final : public ConditionBranchComponent
{
	int m_ItemID { -1 };
	int m_Required {};
	bool m_Remove {};
	bool m_ShowProgress {};

public:
	explicit ItemConditionComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		InitBranchFields(j);
		m_ItemID = j.value("item_id", -1);
		// omitted required means "at least one": zero used to finish the step instantly
		m_Required = std::max(1, j.value("required", 0));
		m_Remove = j.value("remove", false);
		m_ShowProgress = j.value("show_progress", false);

		// the type always meant "everybody" before the choice existed
		if(!j.contains("entire_group"))
			m_EntireGroup = true;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "item_condition";

private:
	bool EvaluateCondition(const ScenarioParticipants& Participants) const override
	{
		return MatchesParticipants(Participants, [this](CPlayer* pPlayer)
		{
			const auto* pItem = pPlayer->GetItem(m_ItemID);
			return pItem && pItem->GetValue() >= m_Required;
		});
	}

	void OnPassed(const ScenarioParticipants& Participants) override
	{
		if(!m_Remove)
			return;
		Participants.ForEach([this](CPlayer* pPlayer)
		{
			if(auto* pItem = pPlayer->GetItem(m_ItemID); pItem && pItem->GetValue() >= m_Required)
				pItem->Remove(m_Required);
		});
	}

	void OnActiveImpl() override
	{
		if(!CItemDescription::Data().contains(m_ItemID))
			return;

		const auto Participants = GetParticipants();
		if(Participants.Empty() || TickBranch(Participants))
			return;

		// the progress line is cosmetic and per participant, so it runs for everybody at once
		if(m_ShowProgress && Scenario()->IsSecondBoundary())
		{
			const auto Objective = Scenario()->ExpandCurrentObjective();
			const int SecondsLeft = BranchSecondsLeft();
			if(m_EntireGroup)
				BroadcastObjectiveProgress(SecondsLeft, "Players ready ({}).", ParticipantProgress(Participants, [this](CPlayer* pPlayer)
				{
					const auto* pItem = pPlayer->GetItem(m_ItemID);
					return pItem && pItem->GetValue() >= m_Required;
				}));
			else
				ForEachScenarioPlayer([this, &Objective, SecondsLeft](CPlayer* pPlayer)
				{
					const auto* pItem = pPlayer->GetItem(m_ItemID);
					if(pItem)
					{
						BroadcastObjectiveProgressTo(pPlayer, Objective, SecondsLeft, "Collect {} ({}/{}).",
							pItem->Info()->GetName(), std::min(pItem->GetValue(), m_Required), m_Required);
					}
				});
		}
	}
};

class ScenarioCheckComponent final : public ConditionBranchComponent
{
	CScenarioExpr m_Expression;
	//! `check_once` of the blueprint; without a timeout the check is single-shot anyway.
	bool m_AuthorCheckOnce {};

	static CScenarioExpr Parse(const nlohmann::json& j)
	{
		std::string Error;
		auto Expression = CScenarioExpr::Parse(j.at("expr").get_ref<const std::string&>(), &Error);
		if(!Expression)
			throw std::invalid_argument("expr: " + Error);
		return std::move(*Expression);
	}

public:
	static constexpr std::string_view Name = "check";

	explicit ScenarioCheckComponent(const nlohmann::json& j) : m_Expression(Parse(j))
	{
		InitCommonFields(j);
		InitBranchFields(j);
		m_AuthorCheckOnce = m_CheckOnce;
	}

private:
	bool ChainImmediateBranch() const override { return true; }
	bool EvaluateCondition(const ScenarioParticipants&) const override { return m_Expression.Eval(*Scenario()) != 0; }
	void OnBranchStarted() override
	{
		m_CheckOnce = m_AuthorCheckOnce || m_TimeoutSeconds <= 0;
		if(m_CheckOnce)
			TickBranch({});
	}
	void OnActiveImpl() override
	{
		if(!TickBranch({}) && m_EntireGroup && Scenario()->IsSecondBoundary())
			BroadcastObjective("Waiting for the shared condition (0/{}).", GetParticipants().Count());
	}
};

class ScenarioMobCondition final : public ConditionBranchComponent
{
	enum class ECondition
	{
		AllDead,
		AnyAlive,
		HpBelow,
		HpAbove,
		NotSpawned,
		Spawned,
		CountAliveBelow,
	};

	std::string m_Tag;
	ECondition m_Condition { ECondition::AllDead };
	int m_Threshold {};

	void ParseCondition(const nlohmann::json& j)
	{
		struct Condition
		{
			const char* m_pKey;
			ECondition m_Type;
			bool m_Numeric;
		};
		static constexpr Condition Conditions[] = {
			{"all_dead", ECondition::AllDead, false},
			{"any_alive", ECondition::AnyAlive, false},
			{"not_spawned", ECondition::NotSpawned, false},
			{"spawned", ECondition::Spawned, false},
			{"hp_below_percent", ECondition::HpBelow, true},
			{"hp_above_percent", ECondition::HpAbove, true},
			{"count_alive_below", ECondition::CountAliveBelow, true},
		};

		const Condition* pSelected = nullptr;
		for(const auto& Entry : Conditions)
		{
			if(!(Entry.m_Numeric ? j.contains(Entry.m_pKey) : j.value(Entry.m_pKey, false)))
				continue;
			if(pSelected)
				throw std::invalid_argument("choose exactly one mob condition");
			pSelected = &Entry;
		}
		if(!pSelected)
			throw std::invalid_argument("choose exactly one mob condition");

		m_Condition = pSelected->m_Type;
		if(!pSelected->m_Numeric)
			return;
		m_Threshold = VariableValue(j, pSelected->m_pKey);
		if(m_Condition == ECondition::CountAliveBelow)
		{
			if(m_Threshold < 1)
				throw std::invalid_argument("count_alive_below must be at least 1");
		}
		else if(m_Threshold < 0 || m_Threshold > 100)
			throw std::invalid_argument("hp percent must be between 0 and 100");
	}

public:
	static constexpr std::string_view Name = "mob_condition";

	/**
	 * @brief A step gate that waits for one condition of a tagged mob group.
	 *
	 * Exactly one condition is required: `all_dead`, `any_alive`, `not_spawned`, `spawned`
	 * (the group was requested and no mob of it is still queued for spawn), `hp_below_percent`,
	 * `hp_above_percent` (0..100) or `count_alive_below`
	 * (the group spawned and fewer than N mobs are alive).
	 */
	explicit ScenarioMobCondition(const nlohmann::json& j)
		: m_Tag(j.value("tag", ""))
	{
		InitCommonFields(j);
		InitBranchFields(j);
		if(m_Tag.empty())
			throw std::invalid_argument("tag is required");
		ParseCondition(j);
	}

private:
	bool ChainImmediateBranch() const override { return true; }
	// Same reading as the formulas `@tag == 0`, `@tag > 0`, `hp(@tag) < N` and `hp(@tag) >= N`:
	// a group that never spawned is neither dead nor wounded (its health reads 100), a group
	// killed outright counts as 0 % health. The hp_above check also waits for the spawn, so a
	// group that is not there yet never satisfies it outright.
	bool EvaluateCondition(const ScenarioParticipants&) const override
	{
		switch(m_Condition)
		{
			case ECondition::AllDead: return Scenario()->WasTagSpawned(m_Tag) && Scenario()->TagAlive(m_Tag) == 0;
			case ECondition::AnyAlive: return Scenario()->WasTagSpawned(m_Tag) && Scenario()->TagAlive(m_Tag) > 0;
			case ECondition::NotSpawned: return !Scenario()->WasTagSpawned(m_Tag);
			// the group was requested and every mob of it is on the ground: nothing is queued any more
			case ECondition::Spawned: return Scenario()->WasTagSpawned(m_Tag) && Scenario()->TagPending(m_Tag) == 0;
			case ECondition::HpBelow: return Scenario()->TagHealth(m_Tag) < m_Threshold;
			case ECondition::HpAbove: return Scenario()->WasTagSpawned(m_Tag) && Scenario()->TagHealth(m_Tag) >= m_Threshold;
			// kill-mobs variant: the group spawned and fewer than N mobs are still alive
			case ECondition::CountAliveBelow: return Scenario()->WasTagSpawned(m_Tag) && Scenario()->TagAlive(m_Tag) < m_Threshold;
		}
		return false;
	}
	void OnActiveImpl() override
	{
		if(!TickBranch({}) && m_EntireGroup && Scenario()->IsSecondBoundary())
			BroadcastObjective("Waiting for the enemy group condition (0/{}).", GetParticipants().Count());
	}
};

/**
 * @brief Routes a tagged mob group by its closest live target distance.
 *
 * The ordered `ranges` array contains inclusive maximum radii. The first matching
 * radius wins; each entry jumps directly to its own step. The measured distance is
 * the closest live source-mob/target pair, so one nearby mob is enough to select a
 * close-range attack phase.
 *
 * `target_mode` is either `participants` (the default) or `mob_tag`. In mob-tag
 * mode, `target_tag` must identify a different tagged group.
 *
 * If no target exists, `no_target_step_id` is used. If a target exists but is beyond
 * every configured radius, `out_of_range_step_id` is used. When either route is
 * empty, the shared timeout/fail behavior applies; with no timeout or fail route the
 * gate keeps watching the live distance.
 */
class ScenarioMobDistanceCondition final : public ConditionBranchComponent
{
	struct DistanceRange
	{
		int m_Radius {};
		StepId m_StepId {};
		std::string m_Label;
	};

	std::string m_Tag;
	std::string m_TargetTag;
	std::string m_TargetMode;
	std::vector<DistanceRange> m_vRanges;
	StepId m_NoTargetStepId {};
	StepId m_OutOfRangeStepId {};
	int m_LastAnnouncedRoute { std::numeric_limits<int>::min() };

	void AnnounceRoute(int RouteIndex, const DistanceRange* pRange = nullptr)
	{
		if(RouteIndex == m_LastAnnouncedRoute)
			return;
		m_LastAnnouncedRoute = RouteIndex;

		if(pRange)
		{
			if(!pRange->m_Label.empty())
				BroadcastObjectiveProgress(BranchSecondsLeft(), "Enemy distance: {}.", pRange->m_Label);
			else
				BroadcastObjectiveProgress(BranchSecondsLeft(), "Closest target is within {} units.", pRange->m_Radius);
		}
		else if(RouteIndex == -1)
			BroadcastObjectiveProgress(BranchSecondsLeft(), "No live target is available. Waiting for a target.");
		else
			BroadcastObjectiveProgress(BranchSecondsLeft(), "Target is beyond all configured distance ranges.");
	}

	std::optional<float> ClosestTargetDistance()
	{
		float BestDistanceSquared = std::numeric_limits<float>::max();
		bool FoundPair = false;
		Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& SourceBot)
		{
			auto* pSource = SourceBot.GetCharacter();
			if(!pSource || !pSource->IsAlive())
				return;

			const vec2 SourcePos = pSource->GetPos();
			const auto Target = FindNearestPosition(SourcePos, 0.f, [&](const auto& Consider)
			{
				if(m_TargetMode == "participants")
				{
					ForEachScenarioPlayer([&](CPlayer* pPlayer)
					{
						auto* pTarget = pPlayer->GetCharacter();
						if(pTarget && pTarget->IsAlive() && pPlayer->GetCID() != SourceBot.GetCID())
							Consider(pTarget->GetPos());
					});
					return;
				}

				Scenario()->ForEachTagged(m_TargetTag, [&](CPlayerBot& TargetBot)
				{
					if(TargetBot.GetCID() == SourceBot.GetCID())
						return;
					auto* pTarget = TargetBot.GetCharacter();
					if(pTarget && pTarget->IsAlive())
						Consider(pTarget->GetPos());
				});
			});
			if(!Target)
				return;

			const float CandidateDistanceSquared = distance_squared(SourcePos, *Target);
			if(!FoundPair || CandidateDistanceSquared < BestDistanceSquared)
			{
				BestDistanceSquared = CandidateDistanceSquared;
				FoundPair = true;
			}
		});

		if(!FoundPair)
			return std::nullopt;
		return std::sqrt(BestDistanceSquared);
	}

public:
	static constexpr std::string_view Name = "mob_distance";

	explicit ScenarioMobDistanceCondition(const nlohmann::json& j)
		: m_Tag(j.value("tag", std::string{})),
		  m_TargetTag(j.value("target_tag", std::string{})),
		  m_TargetMode(j.value("target_mode", std::string("participants"))),
		  m_NoTargetStepId(j.value("no_target_step_id", StepId{})),
		  m_OutOfRangeStepId(j.value("out_of_range_step_id", StepId{}))
	{
		InitCommonFields(j);
		InitBranchFields(j);

		if(m_Tag.empty())
			throw std::invalid_argument("tag is required");
		if(m_TargetMode != "participants" && m_TargetMode != "mob_tag")
			throw std::invalid_argument("target_mode must be participants or mob_tag");
		if(m_TargetMode == "mob_tag")
		{
			if(m_TargetTag.empty())
				throw std::invalid_argument("target_tag is required for mob_tag target mode");
			if(m_TargetTag == m_Tag)
				throw std::invalid_argument("source tag and target tag must differ");
		}
		else if(!m_TargetTag.empty())
			throw std::invalid_argument("target_tag is only valid for mob_tag target mode");

		const auto It = j.find("ranges");
		if(It == j.end() || !It->is_array() || It->empty() || It->size() > 8)
			throw std::invalid_argument("ranges must contain between 1 and 8 distance branches");

		int PreviousRadius = 0;
		for(const auto& Entry : *It)
		{
			if(!Entry.is_object() || !Entry.contains("radius") || !Entry["radius"].is_number_integer())
				throw std::invalid_argument("each distance branch needs an integer radius");
			const double RadiusValue = Entry["radius"].get<double>();
			if(RadiusValue < 1.0 || RadiusValue > 99999.0 || RadiusValue <= double(PreviousRadius))
				throw std::invalid_argument("distance radii must be strictly increasing from 1 to 99999");
			const int Radius = static_cast<int>(RadiusValue);
			const StepId Target = Entry.value("step_id", StepId{});
			if(Target.empty())
				throw std::invalid_argument("each distance branch needs a step_id");
			const std::string Label = Entry.value("label", std::string{});
			m_vRanges.push_back({Radius, Target, Label});
			PreviousRadius = Radius;
		}
	}

private:
	bool ChainImmediateBranch() const override { return true; }
	// This router selects one of several explicit step IDs in OnActiveImpl, so it does not
	// have a single boolean pass condition like mob_condition.
	bool EvaluateCondition(const ScenarioParticipants&) const override { return false; }
	void OnBranchStarted() override { m_LastAnnouncedRoute = std::numeric_limits<int>::min(); }

	void OnActiveImpl() override
	{
		const auto Distance = ClosestTargetDistance();
		if(!Distance)
		{
			AnnounceRoute(-1);
			TickBranchTo(m_NoTargetStepId);
			return;
		}

		for(size_t i = 0; i < m_vRanges.size(); ++i)
		{
			const auto& Range = m_vRanges[i];
			if(*Distance <= float(Range.m_Radius))
			{
				AnnounceRoute(static_cast<int>(i), &Range);
				TickBranchTo(Range.m_StepId);
				return;
			}
		}
		AnnounceRoute(-2);
		TickBranchTo(m_OutOfRangeStepId);
	}
};

#endif
