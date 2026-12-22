#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_BASE_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_BASE_H

#include <scenarios/base/scenario_base.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <string>
#include <utility>
#include <vector>

/**
 * @file base.h
 * @brief The bases a scenario component derives from. No JSON `type` lives here.
 *
 * This is the starting point for a new component: pick a base, then put the class into
 * actions.h ("does something and ends") or conditions.h ("waits for something and decides
 * when the step continues"). Both files are organised by kind of component, not by one file
 * per component, and default.cpp registers a new class with a single line.
 *
 *  - PlayerAwareComponent     — participants of any scenario kind (player, group, world),
 *                               `entire_group`, broadcasts, zone checks;
 *  - ConditionBranchComponent — the same, plus pass_step_id / timeout / fail_step_id, with the
 *                               timer armed by the base.
 */

/**
 * @class ScenarioParticipants
 * @brief Allocation-free view of the players a scenario drives right now.
 *
 * The view keeps the two handles its iteration needs (the scenario and the game server), so a
 * condition can walk the participants as often as it wants — count, any, all, progress text —
 * without building a player list and without allocating. Copying it is copying two pointers.
 *
 * @code
 * void OnActiveImpl() override
 * {
 *     const auto Participants = GetParticipants();
 *     if(Participants.Empty())
 *         return;
 *
 *     if(Participants.All([](CPlayer* pPlayer) { return pPlayer->IsReady(); }))
 *         Finish();
 * }
 * @endcode
 */
class ScenarioParticipants
{
	const ScenarioBase* m_pScenario {};
	CGS* m_pGS {};

public:
	ScenarioParticipants() = default;
	ScenarioParticipants(const ScenarioBase* pScenario, CGS* pGS) : m_pScenario(pScenario), m_pGS(pGS) {}

	//! Visits every participant that is connected right now. No allocation, no stored list.
	template<typename F>
	void ForEach(F&& Func) const
	{
		if(!m_pScenario || !m_pGS)
			return;

		m_pScenario->ForEachClientID([this, &Func](int ClientID)
		{
			if(CPlayer* pPlayer = m_pGS->GetPlayer(ClientID))
				Func(pPlayer);
		});
	}

	//! Number of participants that satisfy `Pred`.
	template<typename P>
	int CountIf(P&& Pred) const
	{
		int Count = 0;
		ForEach([&Count, &Pred](CPlayer* pPlayer)
		{
			if(Pred(pPlayer))
				++Count;
		});
		return Count;
	}

	//! Number of participants that are connected right now.
	int Count() const
	{
		return CountIf([](CPlayer*) { return true; });
	}

	//! True when nobody takes part right now: a gate must not complete on an empty set.
	bool Empty() const { return Count() == 0; }

	//! True when at least one participant satisfies `Pred` (false without participants).
	template<typename P>
	bool Any(P&& Pred) const { return CountIf(std::forward<P>(Pred)) > 0; }

	//! True when no participant satisfies `Pred` (also true without participants).
	template<typename P>
	bool None(P&& Pred) const { return CountIf(std::forward<P>(Pred)) == 0; }

	//! True when every participant satisfies `Pred` (false without participants).
	template<typename P>
	bool All(P&& Pred) const
	{
		bool Seen = false;
		bool Passed = true;
		ForEach([&](CPlayer* pPlayer)
		{
			Seen = true;
			Passed = Passed && Pred(pPlayer);
		});
		return Seen && Passed;
	}
};

/**
 * @class PlayerAwareComponent
 * @brief Base of every scenario component: scenario access plus the participants of the run.
 *
 * Every component derives from this class, in every scenario kind — the type of the scenario
 * is never part of a component's type, the scenario answers everything kind specific itself
 * (participants, doors, lives, flags, completion). The helpers below are the only way a
 * component should reach the players: the scenario decides who participates, so the same
 * component serves a tutorial, a dungeon and a world.
 *
 * @code
 * class ScenarioWaitComponent final : public PlayerAwareComponent
 * {
 *     ...
 *     void OnActiveImpl() override { Finish(); }
 * };
 * @endcode
 *
 * The helpers are templates on purpose: the lambdas stay inline, and a per-tick loop neither
 * builds a player vector nor pays the std::function indirection. GetPlayers() is for the cases
 * that need the list itself, and only once per step.
 */
class PlayerAwareComponent : public StepComponent
{
protected:
	static constexpr int64_t Deadline(int Tick, int TickSpeed, int Seconds)
	{
		return int64_t(Tick) + int64_t(TickSpeed) * Seconds;
	}

	//! Participants, resolved on demand. No allocation; use it in every per-tick path.
	ScenarioParticipants GetParticipants() const
	{
		return ScenarioParticipants(Scenario(), GS());
	}

	//! Participants as a list. Allocates: only for a one-time setup that needs the list.
	std::vector<CPlayer*> GetPlayers() const
	{
		const ScenarioBase* pScenario = Scenario();
		return pScenario ? pScenario->GetPlayers() : std::vector<CPlayer*>();
	}

	//! Visits every participant that is currently connected. No allocation.
	template<typename F>
	void ForEachScenarioPlayer(F&& Func) const
	{
		GetParticipants().ForEach(std::forward<F>(Func));
	}

	/**
	 * @brief True when the participants satisfy `Pred` the way the component was configured.
	 *
	 * `entire_group: false` (the default) means "at least one participant", `true` means
	 * "every participant". An empty participant set never satisfies anything: a gate must not
	 * open just because nobody is there yet.
	 */
	template<typename P>
	bool MatchesParticipants(const ScenarioParticipants& Participants, P Pred) const
	{
		return m_EntireGroup ? Participants.All(Pred) : Participants.Any(Pred);
	}

	//! MatchesParticipants() for a component that needs the participants once.
	template<typename P>
	bool MatchesParticipants(P Pred) const
	{
		return MatchesParticipants(GetParticipants(), Pred);
	}

	int SecondsUntil(int64_t DeadlineTick) const
	{
		const int TickSpeed = std::max(1, Server()->TickSpeed());
		const int64_t TicksLeft = std::max<int64_t>(0, DeadlineTick - Server()->Tick());
		return static_cast<int>((TicksLeft + TickSpeed - 1) / TickSpeed);
	}

	template<typename... Args>
	void BroadcastObjectiveProgressTo(CPlayer* pPlayer, const std::string& Objective, int SecondsLeft, const char* pText, const Args&... args) const
	{
		const int ClientID = pPlayer->GetCID();
		std::string Message = fmt_localize(ClientID, pText, args...);
		const auto Heading = Objective.empty() ? std::string {} : fmt_localize(ClientID, Objective.c_str());
		if(!Heading.empty() && Heading != Message)
			Message = Heading + "\n" + Message;
		if(SecondsLeft >= 0)
			Message += "  " + fmt_localize(ClientID, "Time left: {}s", SecondsLeft);
		GS()->AddBroadcast(ClientID, Message.c_str(), BroadcastPriority::GameHighlight, Server()->TickSpeed());
	}

	template<typename... Args>
	void BroadcastObjectiveProgress(int SecondsLeft, const char* pText, const Args&... args) const
	{
		if(!GS() || !Server())
			return;
		const auto Objective = Scenario()->ExpandCurrentObjective();
		ForEachScenarioPlayer([this, &Objective, SecondsLeft, pText, &args...](CPlayer* pPlayer)
		{
			BroadcastObjectiveProgressTo(pPlayer, Objective, SecondsLeft, pText, args...);
		});
	}

	//! Whether the participant's character stands within `Radius` of `Position`.
	static bool IsCharacterNear(const CPlayer* pPlayer, vec2 Position, float Radius)
	{
		const auto* pChr = pPlayer ? pPlayer->GetCharacter() : nullptr;
		return pChr && distance(pChr->GetPos(), Position) < Radius;
	}
};

// -------------------------------------------------------
// Condition with branches
// -------------------------------------------------------

class TimedObjectiveComponent : public PlayerAwareComponent
{
	StepId m_Success, m_Expired;
	ScenarioNumberField m_Timeout {};
	int64_t m_Deadline {};

protected:
	void InitObjectiveFields(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Success = j.value("pass_step_id", "");
		m_Expired = j.value("fail_step_id", "");
		m_Timeout = ParseNumberField(j, "timeout", 0);
	}

	void FinishObjective() { FinishBranch(m_Success); }
	int ObjectiveSecondsLeft() const { return m_Deadline ? SecondsUntil(m_Deadline) : -1; }
	virtual void StartObjective() = 0;
	virtual void TickObjective() = 0;

private:
	void OnStartImpl() final
	{
		const int Seconds = EvalNumberField(m_Timeout);
		m_Deadline = Seconds > 0 && !m_Expired.empty() && Server() ?
			Deadline(Server()->Tick(), Server()->TickSpeed(), Seconds) : 0;
		StartObjective();
	}

	void OnActiveImpl() final
	{
		TickObjective();
		if(!m_Finished && m_Deadline && Server()->Tick() >= m_Deadline)
			FinishBranch(m_Expired);
	}
};

/**
 * @class ConditionBranchComponent
 * @brief Base of the "gate" components: they hold the step until a condition is met.
 *
 * The three optional JSON fields are shared by every gate, so they are implemented once:
 *
 * | field          | meaning                                                        |
 * | -------------- | -------------------------------------------------------------- |
 * | `pass_step_id` | step to jump to when the condition is met (default: next step)  |
 * | `timeout`      | seconds to wait before failure (default: no timer)              |
 * | `fail_step_id` | jump on false immediately or after the configured timeout      |
 *
 * The timer is armed by the base, so a gate writes only its condition and its tick:
 * @code
 * class ScenarioMovementConditionComponent final : public ConditionBranchComponent
 * {
 * protected:
 *     bool EvaluateCondition(const ScenarioParticipants& Participants) const override;
 *
 * private:
 *     void OnActiveImpl() override { TickBranch(GetParticipants()); }
 * };
 * @endcode
 *
 * The participants are passed in, so one tick resolves them once and reuses the view for the
 * condition, the timeout and the progress text. `entire_group` (see StepComponent) and
 * BroadcastObjective() — the same line with the time left appended — complete the interface,
 * so the gates of this file differ only in their condition text.
 */
class ConditionBranchComponent : public PlayerAwareComponent
{
protected:
	bool m_CheckOnce {};
	StepId m_PassStepId {};
	StepId m_FailStepId {};
	ScenarioNumberField m_Timeout {};
	int m_TimeoutSeconds { 0 };
	int64_t m_TimeoutTick { 0 };

	void InitBranchFields(const nlohmann::json& j)
	{
		m_PassStepId = j.value("pass_step_id", StepId {});
		m_FailStepId = j.value("fail_step_id", StepId {});
		m_Timeout = ParseNumberField(j, "timeout", 0);
		m_CheckOnce = j.value("check_once", false);
	}

	//! Arms the timeout; call it from OnStartImpl().
	void StartBranchTimer()
	{
		const IServer* pServer = Server();
		m_TimeoutSeconds = std::max(0, EvalNumberField(m_Timeout));
		m_TimeoutTick = (m_TimeoutSeconds > 0 && pServer)
			? Deadline(pServer->Tick(), pServer->TickSpeed(), m_TimeoutSeconds)
			: 0;
	}

	//! Seconds left before the gate gives up; -1 when no timeout is configured.
	int GetTimeoutSecondsLeft() const
	{
		return m_TimeoutSeconds > 0 && Server() ? SecondsUntil(m_TimeoutTick) : -1;
	}

	bool IsTimedOut() const
	{
		if(m_TimeoutSeconds <= 0)
			return false;

		const IServer* pServer = Server();
		return pServer && pServer->Tick() >= m_TimeoutTick;
	}

	/**
	 * @brief Broadcasts the objective line of the gate, with the time left appended.
	 *
	 * A gate without a timeout shows the plain line, a timed gate adds " Time left: Ns" to
	 * the very same text, so each gate writes its message once and never repeats the timer.
	 */
	template<typename... Args>
	void BroadcastObjective(const char* pFormat, const Args&... args) const
	{
		BroadcastObjectiveProgress(GetTimeoutSecondsLeft(), pFormat, args...);
	}

	//! Ends the gate as passed, optionally jumping to `pass_step_id`.
	void FinishPassed()
	{
		FinishBranch(m_PassStepId);
	}

	//! Ends the gate as timed out, optionally jumping to `fail_step_id`.
	void FinishTimedOut()
	{
		FinishBranch(m_FailStepId);
	}

	bool ShouldFail() const
	{
		return m_CheckOnce || (!m_FailStepId.empty() && !m_TimeoutSeconds) || IsTimedOut();
	}

	virtual void OnPassed(const ScenarioParticipants&) { }
	virtual void OnBranchStarted() { }

	//! The condition itself, evaluated for the given participants.
	virtual bool EvaluateCondition(const ScenarioParticipants& Participants) const = 0;

	//! Evaluates the condition and the timeout for one tick. Returns true when the gate ended.
	bool TickBranch(const ScenarioParticipants& Participants)
	{
		if(EvaluateCondition(Participants))
		{
			OnPassed(Participants);
			FinishPassed();
			return true;
		}

		if(ShouldFail())
		{
			FinishTimedOut();
			return true;
		}

		return false;
	}

private:
	//! Being a gate means having a timer: the base arms it, so no gate can forget it.
	void OnStartImpl() final
	{
		StartBranchTimer();
		OnBranchStarted();
	}
};

#endif
