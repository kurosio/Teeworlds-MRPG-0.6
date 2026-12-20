#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_H

#include <base/types.h>

#include <scenarios/base/scenario_doors.h>
#include <scenarios/base/scenario_step.h>

#include <functional>
#include <map>
#include <vector>

class CGS;
class IServer;
class CPlayer;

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
 * (dungeon) or a whole world. That difference is expressed by the virtual questions below
 * (GetPlayers / ForEachClientID / GetClientsMask / IsParticipant), so a component or a shared
 * objective entity never has to inspect the concrete scenario type.
 *
 * Scenario kinds (see scenario_base_player.h, scenario_base_group.h, scenario_base_world.h)
 * usually only add their state, they do not touch the step machinery.
 */
class ScenarioBase
{
private:
	CGS* m_pGS {};
	//! Id of this scenario inside its manager, set by Bind() (0 when not registered).
	int m_ScenarioID {};
	std::map<StepId, ScenarioStep, std::less<>> m_mSteps {};
	std::vector<StepId> m_vStepOrder {};
	StepId m_StartStepId {};
	StepId m_CurrentStepId {};
	bool m_Running {};
	//! Doors of the scenario, keyed by the blueprint key; they outlive the step that created them.
	ScenarioDoors m_vDoors;

protected:
	// --- hooks for the scenario kinds --------------------------------------------------

	//! Builds the steps; called once by Start(). The default parses the blueprint.
	virtual void OnSetupScenario() { }
	virtual void OnScenarioStart() { }
	virtual void OnScenarioEnd() { }
	//! The scenario cannot continue while a participant is between lives (default: never).
	virtual bool OnPauseConditions() { return false; }
	//! The scenario has nobody left to run for (default: never).
	virtual bool OnStopConditions() { return false; }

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
	void AdvanceStep();
	bool IsFinished() const noexcept { return m_CurrentStepId == END_SCENARIO_STEP_ID; }

	//! Registers a step; the first registered step becomes the start step.
	[[nodiscard]] ScenarioStep& AddStep(StepId ID, std::string Message = "", int DelayTicks = -1);

public:
	ScenarioBase() noexcept = default;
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
	 * The door blocks and is visible exactly for the current participants, so the same call
	 * serves a single-player scenario (one client) and a dungeon or world (the whole group).
	 * Doors follow the participants for the rest of the scenario until a step removes them.
	 */
	bool CreateDoor(const std::string& Key, vec2 Position);
	//! Removes the door created under the key; does nothing when there is none.
	bool RemoveDoor(std::string_view Key);
	bool HasDoor(std::string_view Key) const { return m_vDoors.Has(Key); }

	// --- shared server access ----------------------------------------------------------

	CGS* GS() const noexcept { return m_pGS; }
	IServer* Server() const noexcept;
	bool IsRunning() const noexcept { return m_Running; }

	// --- participants: the only thing scenario kinds differ in -------------------------

	/**
	 * @brief Players this scenario currently drives.
	 *
	 * Empty for a scenario without participants (a group that was registered before the
	 * players were added, for example). Prefer ForEachClientID() in per-tick code: this
	 * method builds a vector, the other one does not.
	 */
	virtual std::vector<CPlayer*> GetPlayers() const { return {}; }
	//! Client ids of the players above, without building a player list.
	virtual void ForEachClientID(const std::function<void(int)>& /*Func*/) const { }
	//! Bit mask of the participating clients (0 when there is nobody), for broadcasts and objectives.
	virtual int64_t GetClientsMask() const { return 0; }
	//! Whether the client takes part in the scenario right now.
	virtual bool IsParticipant(int ClientID) const { return false; }
	//! Whether the scenario drives a group (dungeon, world) instead of a single player.
	virtual bool IsGroupScenario() const { return false; }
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

	int GetScenarioID() const noexcept { return m_ScenarioID; }
};

#endif
