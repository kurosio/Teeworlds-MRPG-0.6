#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_H

#include <base/types.h>

#include <scenarios/base/scenario_actors.h>
#include <scenarios/base/scenario_ballot.h>
#include <scenarios/base/scenario_doors.h>
#include <scenarios/base/scenario_kind.h>
#include <scenarios/base/scenario_step.h>

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

class CGS;
class IServer;
class CPlayer;
class CPlayerBot;
class ScenarioEvents;

/**
 * @file scenario_base.h
 * @brief The scenario runner: it owns the steps of a blueprint and moves between them.
 *
 * A scenario reads a blueprint JSON once (SetupFromBlueprint), then the owning manager calls
 * Start() and Tick() every server tick:
 *
 * @code
 * Tick()
 *   ├─ OnStopConditions()?     -> Stop()                 (the participants are gone)
 *   ├─ OnPauseConditions()?    -> nothing this tick       (a player is respawning)
 *   ├─ current step: Tick()     (components get OnActive)
 *   ├─ step completed?          -> AdvanceStep()          (branch target or next step)
 *   └─ no next step             -> Stop()
 * @endcode
 *
 * The class does not know whether it drives one player (tutorial, quest scene), a group
 * (dungeon) or a whole world. That difference is expressed by the two virtual questions below
 * (ForEachClientID / IsParticipant); the player list and the client mask are derived from them
 * once, here, so a component or a shared objective entity never inspects the scenario type.
 *
 * Scenario kinds (see scenario_base_player.h, scenario_base_group.h, scenario_base_world.h)
 * usually only add their state, they do not touch the step machinery.
 */
class ScenarioBase : public IScenarioExprContext
{
	friend class ScenarioEvents;
public:
	//! Interaction rules the participants have to follow while the scenario runs.
	enum ScenarioFlags
	{
		SCENARIOFLAG_NONE = 0,
		SCENARIOFLAG_DISABLE_GROUP_DAMAGE = 1 << 0,
		SCENARIOFLAG_DISABLE_GROUP_COLLISION = 1 << 1,
		SCENARIOFLAG_DISABLE_GROUP_HOOKING = 1 << 2,
		SCENARIOFLAG_DISABLE_GROUP_PVP = 1 << 3,
	};

	//! One item granted by the completion components (the manager fills this from the context).
	struct RewardEntry
	{
		int m_ItemID {};
		int m_Value {};
		float m_Chance {};
	};

private:
	friend class ScenarioStep;
	CGS* m_pGS {};
	//! Id of this scenario inside its manager, set by Bind() (0 when not registered).
	int m_ScenarioID {};
	std::map<StepId, ScenarioStep, std::less<>> m_mSteps {};
	std::vector<StepId> m_vStepOrder {};
	StepId m_StartStepId {};
	StepId m_CurrentStepId {};
	bool m_Running {};
	//! Invalid component/step data aborts setup instead of silently running an incomplete script.
	bool m_InvalidBlueprint {};
	//! While a step called through `call_step_id` runs: where the scenario continues when it
	//! completes without a link of its own (see AdvanceStep).
	std::optional<StepId> m_PhaseReturnStepId {};
	//! Blueprint the scenario is built from; the default OnSetupScenario() parses it.
	nlohmann::json m_Blueprint {};
	//! Doors of the scenario, keyed by the blueprint key; they outlive the step that created them.
	ScenarioDoors m_Doors;
	//! Actors of the scenario, keyed by the blueprint tag; like the doors they outlive steps.
	ScenarioActors m_Actors;
	std::unique_ptr<ScenarioEvents> m_pEvents;
	std::optional<StepId> m_QueuedStep;

	struct TaggedMob
	{
		int m_MobID;
		bool m_KeepScenario;
	};
	std::map<std::string, std::map<int, TaggedMob>, std::less<>> m_TaggedMobs;
	//! Tags that spawned at least once in this run: "all dead" needs a group that existed.
	std::set<std::string, std::less<>> m_SpawnedTags;
	void ClearTagged(bool KeepScenario);

	struct MobPin
	{
		CPlayerBot* m_pBot {};
		vec2 m_Pos {};
		int m_Pins {};
		int m_Shields {};
		bool m_MovementDisabled {};
		bool m_Invulnerable {};
	};
	//! Mobs an attack round holds in place, by client id: one entry per mob, shared by every
	//! component of the scenario, so the state is stored once and given back once (see PinMob).
	std::map<int, MobPin> m_MobPins;
	MobPin& FreshMobPin(CPlayerBot& Bot);
	void RestoreMobPin(CPlayerBot& Bot, const MobPin& Pin) const;
	void PruneMobPins();
	void ClearMobPins();

	// --- state every scenario kind shares (a step component may read/write all of it) ---
	std::map<std::string, int, std::less<>> m_Variables;
	// Active mob_attack components publish the tick of their next real Strike().
	// The earliest one owns the single visible Projectile telegraph for this scenario.
	std::map<const void*, int64_t> m_MobAttackPreviewTicks;
	int m_Lives {};
	int m_ScenarioFlags {};
	std::optional<vec2> m_SpawnPos {};
	std::vector<RewardEntry> m_vRewards {};
	//! Set by CompleteScenario(), consumed by Tick(): the scenario ends as completed.
	bool m_CompleteRequested {};

	struct GroupPolicy
	{
		int m_ResolveAfterSeconds {};
		int m_MinParticipants {1};
		double m_MinRatio {};
	};
	std::optional<GroupPolicy> m_GroupPolicy;
	int64_t m_ScenarioStartTick {};
	struct CutsceneGroup
	{
		std::string m_ID, m_Invoke, m_Tag;
		StepId m_SkipTo;
		std::optional<vec2> m_Center;
		float m_Radius {};
		int m_SkipAfter {}, m_InvokeAfter {};
		int64_t m_PlannedTicks {};
		bool m_Vote {};
		bool m_Grant {};
	};
	std::vector<CutsceneGroup> m_vCutscenes;
	std::map<StepId, size_t, std::less<>> m_CutsceneSteps;
	std::set<size_t> m_SkippedCutscenes;
	std::set<int> m_DetachedClients;
	std::set<std::pair<StepId, size_t>> m_PlayedSounds;
	std::optional<size_t> m_ActiveCutscene;
	ScenarioBallot m_SkipBallot;
	std::map<int, unsigned> m_ParticipantRevisions;
	bool TickCutsceneVote(bool Announce = true);
	void SkipCutsceneGroup();
	int64_t m_CutsceneTick {}, m_StepArrivalTick {};
	bool m_StepStarted {}, m_CutsceneInvoked {};
	void SetupCutscenes(const nlohmann::json& Blueprint);
	void EnterStep(const StepId& ID, bool Invoked = false);
	bool TryStartStep();
	void EndCutscene(const char* pEvent);
	StepId ResolveCutsceneTarget(StepId Target) const;
	std::set<int> m_CinematicClients;
	void ClearCinematic();

protected:
	// --- hooks for the scenario kinds --------------------------------------------------

	/**
	 * @brief Builds the steps; called once by Start().
	 *
	 * The default parses the blueprint the scenario was constructed with, so a scenario class
	 * that is defined by its JSON has nothing to override. A kind that builds steps by hand
	 * overrides this and ignores the blueprint.
	 */
	virtual void OnSetupScenario() { SetupFromBlueprint(m_Blueprint); }
	virtual void OnScenarioStart() { }
	virtual void OnScenarioEnd() { }
	//! Runs when a component completes the scenario (dungeon: the mode awards the group).
	virtual void OnScenarioComplete() { }
	//! The scenario cannot continue while a participant is between lives (default: never).
	virtual bool OnPauseConditions() { return false; }
	//! The scenario has nobody left to run for (default: never).
	virtual bool OnStopConditions() { return false; }

	/**
	 * @brief Stores the blueprint this scenario is built from.
	 *
	 * Called by the constructor of a concrete scenario (every kind reads the same blueprint
	 * shape), so the JSON travels with the scenario instead of with each class.
	 */
	void SetBlueprint(const nlohmann::json& Blueprint) { m_Blueprint = Blueprint; }

	/**
	 * @brief Registers every step of a blueprint and picks its first step as the start one.
	 *
	 * All scenario kinds read the same blueprint shape, so their OnSetupScenario() is one
	 * call to this instead of repeated JSON checks. Parsing replaces the steps, so calling
	 * it twice never duplicates components. A step without a `components` list is kept (it
	 * completes immediately) instead of silently disappearing from the blueprint.
	 * @code{.json}
	 * { "steps": [ { "id": "...", "msg_info": "...", "delay": -1,
	 *                "completion_logic": "all_of", "components": [ ... ] } ] }
	 * @endcode
	 */
	void SetupFromBlueprint(const nlohmann::json& Blueprint);

	// --- step machinery ----------------------------------------------------------------

	ScenarioStep* GetCurrentStep();
	const ScenarioStep* GetCurrentStep() const;
	void AdvanceStep(std::optional<StepId> Target = std::nullopt, bool EventInvocation = false);
	bool IsFinished() const noexcept { return m_CurrentStepId == END_SCENARIO_STEP_ID; }

	//! Registers a step; the first registered step becomes the start step.
	[[nodiscard]] ScenarioStep& AddStep(StepId ID, std::string Message = "", int DelayTicks = -1);

public:
	ScenarioBase() noexcept;
	virtual ~ScenarioBase();

	// --- runner API, called by the scenario managers (gamecontext) ----------------------

	/**
	 * @brief Binds the game server and the scenario id. Must be called once, before Start().
	 *
	 * A scenario without a bound server cannot run: GS()/Server() would be null.
	 */
	void Bind(CGS* pGS, int ScenarioID = 0) noexcept;

	//! Prepares the steps (OnSetupScenario) and starts the first one. Ignores a repeat call.
	void Start();
	//! One server tick of the current step; see the state machine in the file comment.
	void Tick();
	//! Ends the current step and the scenario (OnScenarioEnd). Ignores a repeat call.
	void Stop();

	// --- doors: one model for every scenario kind ---------------------------------------

	/**
	 * @brief Creates a door under the blueprint key, or replaces the existing one.
	 *
	 * The door belongs to the scenario: it stops the participants (and the mobs of the scenario)
	 * and only they see it, so two single-player scenarios on the same map stay independent. The
	 * door stays until a step removes it or the scenario stops.
	 */
	bool CreateDoor(const std::string& Key, vec2 Position);
	//! Removes the door created under the key; does nothing when there is none.
	bool RemoveDoor(std::string_view Key);

	/**
	 * @brief Creates the actor of the tag, or replaces the existing one (see scenario_actors.h).
	 *
	 * Only the participants see the actor; it stays until RemoveActor() or until the scenario
	 * stops, whatever step created it.
	 */
	CPlayerBot* CreateActor(const std::string& Tag, ScenarioActors::CreateParams Params);
	//! Removes the actor of the tag; does nothing when there is none.
	bool RemoveActor(std::string_view Tag) { return m_Actors.Remove(Tag); }
	CPlayerBot* FindActor(std::string_view Tag) const { return m_Actors.Find(Tag); }
	ScenarioActorState* GetActorState(std::string_view Tag) const { return m_Actors.State(Tag); }
	/**
	 * @brief Points an actor reference at its current target: the client id of the actor of
	 *        `Ref.m_Tag`, or of the participant nearest to `From`. A point needs nothing.
	 * @return the position of the target, nullopt when there is none right now.
	 */
	std::optional<vec2> ResolveActorRef(ActorRef& Ref, vec2 From) const;
	//! Position of an actor's character, nullopt while it has none.
	std::optional<vec2> ActorPosition(std::string_view Tag) const;
	//! Resolves the targets of every actor and hands the fighters their enemies (each tick).
	void SyncActors();

	CPlayerBot* FindScenarioMob(int ClientID, int MobID) const;
	void DespawnScenarioMob(int ClientID, int MobID, bool KillCharacter) const;
	void AddTagged(const std::string& Tag, const CPlayerBot& Bot, bool KeepScenario);
	void ForEachTagged(std::string_view Tag, const std::function<void(CPlayerBot&)>& Func);
	int CountTagged(std::string_view Tag);
	bool HasPendingTagged(std::string_view Tag) const;
	//! Read-only views of a tagged group (they never change the registry, unlike ForEachTagged).
	bool WasTagSpawned(std::string_view Tag) const { return m_SpawnedTags.contains(Tag); }
	//! Living mobs of the tag plus the ones waiting to spawn.
	int TagAlive(std::string_view Tag) const;
	//! Lowest health of the living mobs in percent: 0 once the spawned group is gone, 100 before
	//! it ever spawned.
	int TagHealth(std::string_view Tag) const;
	//! Bots of the tag that have not produced a live character yet (still queued for spawn).
	//! Unlike TagAlive it does not count a mob whose character already lived and died, only the
	//! ones that never appeared; see `spawned` in mob_condition.
	int TagPending(std::string_view Tag) const;
	bool IsTagged(std::string_view Tag, const CPlayer& Player) const;
	void DespawnTagged(std::string_view Tag);

	// --- pinned mobs: an attack round holds its mobs exactly where they stood --------------

	/**
	 * @brief Holds the mob in the air and stops its movement for one attack round.
	 *
	 * Every PinMob needs its own UnpinMob: what the mob looked like before is stored on the
	 * first pin and put back by the last one, so two attacks in one step release the mob
	 * together instead of leaving it frozen for good. Pinning again while the mob is held
	 * keeps the point the first round took it at.
	 */
	void PinMob(CPlayerBot& Bot);
	//! One round less; the mob walks and falls again when no round holds it.
	void UnpinMob(CPlayerBot& Bot);
	//! Keeps the mob at the point its first pin took it from; does nothing when nothing holds it.
	void EnforceMobPin(CPlayerBot& Bot);
	//! Overrides the shield of the mob for one component; the first override stores its own flag.
	void ShieldMob(CPlayerBot& Bot, bool Invulnerable);
	//! One component less; the last override restores the shield the mob spawned with.
	void UnshieldMob(CPlayerBot& Bot);

	// --- scenario state: the same for a single player, a group and a world ---------------

	int GetVariable(std::string_view Name) const;
	void UpdateMobAttackPreview(const void* Owner, int64_t StrikeTick);
	void RemoveMobAttackPreview(const void* Owner);
	bool IsNextMobAttackPreview(const void* Owner) const;
	int Name(std::string_view Name) const override;
	int Variable(std::string_view Name) const override { return GetVariable(Name); }
	int Random(int Min, int Max) override;
	int Tag(std::string_view Tag, bool Health) const override { return Health ? TagHealth(Tag) : TagAlive(Tag); }
	void UpdateVariable(const std::string& Name, std::string_view Operation, int Value);
	void SetVariable(const std::string& Name, int Value) { m_Variables.insert_or_assign(Name, Value); }
	//! Replaces `${name}` with the variable and any other `${formula}` (`${@wave}`,
	//! `${hp(@boss)}`, `${${kills} * 10}`) with its value; what does not resolve stays as typed.
	std::string ExpandVariables(std::string_view Text);
	std::string ExpandCurrentObjective();

	//! Lives left to the participants; the owning mode spends one per death.
	int GetLives() const { return m_Lives; }
	void SetLives(int Lives) { m_Lives = std::max(0, Lives); }
	void AddLives(int64_t Lives) { SetLives(static_cast<int>(std::clamp<int64_t>(m_Lives + Lives, 0, INT32_MAX))); }
	//! Spends one life. False when there was none left, so the caller decides what happens.
	bool ConsumeLife();

	int GetScenarioFlags() const { return m_ScenarioFlags; }
	void SetScenarioFlags(int Flags) { m_ScenarioFlags = Flags; }
	bool HasScenarioFlag(ScenarioFlags Flag) const { return (m_ScenarioFlags & Flag) != 0; }

	//! Respawn point of the participants; overrides the world spawn while it is set.
	void SetSpawnPos(vec2 Position) { m_SpawnPos = Position; }
	std::optional<vec2> GetSpawnPos() const { return m_SpawnPos; }
	void ResetSpawnPos() { m_SpawnPos.reset(); }

	void SetCompletionRewards(std::vector<RewardEntry> vRewards) { m_vRewards = std::move(vRewards); }
	const std::vector<RewardEntry>& GetCompletionRewards() const { return m_vRewards; }

	/**
	 * @brief Ends the scenario as completed, on this tick.
	 *
	 * The kind hook OnScenarioComplete() runs first (the dungeon mode awards the group), then
	 * the current step ends and the scenario stops, so a completion component does not have to
	 * know how its scenario is torn down.
	 */
	void CompleteScenario();

	// --- shared server access ----------------------------------------------------------

	CGS* GS() const noexcept { return m_pGS; }
	IServer* Server() const noexcept;
	bool IsRunning() const noexcept { return m_Running; }

	// --- participants: the only thing scenario kinds differ in -------------------------

	/**
	 * @brief Visits the client ids of the participants. The only primitive a kind overrides.
	 *
	 * A single-player scenario answers with its one client, a group with its member set and a
	 * world with the members that are still in the scenario world, so every other participant
	 * question below is answered once, here in the base class.
	 */
	virtual void ForEachClientID(const std::function<void(int)>& /*Func*/) const { }
	//! Whether the client takes part in the scenario right now.
	virtual bool IsParticipant(int ClientID) const { return false; }
	//! A live participant in this scenario's active world; dead/respawning players are not active.
	virtual bool IsParticipantActive(int ClientID) const;
	//! True only after the configured group-policy deadline (never for single-player runs).
	bool IsGroupQuorumActive() const;
	//! Checks the active-participant quorum; caller passes live participants and those who passed.
	int GetParticipantCount() const;
	//! Participants the group policy requires for a roster of this size: the configured
	//! minimum and ratio, but never more than the roster itself, so a smaller group than
	//! the configured minimum still completes when everyone present passes.
	int GetEntireGroupRequired(int TotalParticipants) const;
	bool IsEntireGroupSatisfied(int TotalParticipants, int ActiveParticipants, int SatisfiedParticipants) const;
	/**
	 * @brief Players this scenario currently drives.
	 *
	 * Allocates: use it where the list itself is needed (weights, a one-time setup), and
	 * ForEachClientID() in per-tick code.
	 */
	std::vector<CPlayer*> GetPlayers() const;
	//! Bit mask of the participating clients (0 when there is nobody), for broadcasts and objectives.
	int64_t GetClientsMask() const;
	//! Whether the scenario drives a group (dungeon, world) instead of a single player.
	virtual bool IsGroupScenario() const { return false; }
	/**
	 * @brief The kind of run this is: one SceneKind of scenario_kind.h.
	 *
	 * Answered by the concrete scenario class, because the kind is what a blueprint cannot say
	 * about itself: a step component checks it against its own SceneKinds before it is created.
	 */
	virtual int GetSceneKind() const = 0;
	/**
	 * @brief Client id to bind scenario objective entities to.
	 *
	 * A single-player scenario owns its entities by that player (they disappear with him),
	 * a group scenario returns -1: an objective has to survive the leave of one member.
	 */
	virtual int GetObjectiveOwnerID() const { return -1; }

	// --- timing helpers: no component has to write `Tick() % TickSpeed()` by hand ------

	/**
	 * @brief True `Rate` times per second, on the first tick of each interval.
	 *
	 * Examples: IsTickOf(1) once a second (broadcasts), IsTickOf(2) twice a second (the
	 * capture-point marker). A zero tick speed or rate yields false instead of dividing by zero.
	 */
	bool IsTickOf(int Rate) const;
	//! Once per second: the usual rate for objective texts and progress updates.
	bool IsSecondBoundary() const { return IsTickOf(1); }
	//! Twice per second: the rate for visual markers (hammer hits).
	bool IsHalfSecondBoundary() const { return IsTickOf(2); }

	bool ClaimSound(const IStepComponent* pComponent);
	bool HandleCutsceneCommand(int ClientID, bool Skip, bool Support = true);
	unsigned ParticipantRevision(int ClientID) const;
	bool IsVoteEligible(int ClientID, unsigned Revision) const;
	bool IsDetached(int ClientID) const { return m_DetachedClients.contains(ClientID); }
	void ForgetDetachedClient(int ClientID) { m_DetachedClients.erase(ClientID); ++m_ParticipantRevisions[ClientID]; }
	void GrantCompletionRewards(CPlayer* pPlayer) const;
	void SetCinematic(bool On);
	void ClearCinematic(int ClientID);
	int64_t CurrentStepStartTick() const;
	int GetScenarioID() const noexcept { return m_ScenarioID; }
};

#endif
