#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_ACTORS_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_ACTORS_H

#include <base/vmath.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class CGS;
class CPlayerBot;
class CDialogStep;

//! Lines of a dialogue window; shared, so an open window outlives a replaced actor safely.
using ActorDialog = std::vector<CDialogStep>;

/**
 * @struct ActorRef
 * @brief Something an actor walks to, faces or follows: a point, another actor, a player or the group.
 *
 * The scenario resolves `m_Tag` (actor), "the nearest participant" (player) and "the heart of the
 * group" (group) into a client id every tick (ScenarioBase::SyncActors), so a target that moves,
 * respawns, joins or leaves stays the target. The bot only reads `m_ClientID` / `m_Pos`.
 */
struct ActorRef
{
	enum class EKind
	{
		Point,
		Actor,
		//! the participant nearest to the actor
		Player,
		//! the participant nearest to the middle of all participants (alone: that one player)
		Group
	};

	EKind m_Kind {EKind::Point};
	vec2 m_Pos {};
	std::string m_Tag {};
	//! Resolved target for Actor / Player / Group; -1 while there is none.
	int m_ClientID {-1};

	bool IsPoint() const { return m_Kind == EKind::Point; }
	//! "point" | "actor" | "player" | "group"; anything else is a point.
	static EKind ParseKind(std::string_view Kind)
	{
		if(Kind == "actor")
			return EKind::Actor;
		if(Kind == "player")
			return EKind::Player;
		if(Kind == "group")
			return EKind::Group;
		return EKind::Point;
	}
};

/**
 * @struct ActorPatrolPoint
 * @brief One point of a patrol and how long the actor stays on it.
 */
struct ActorPatrolPoint
{
	vec2 m_Pos {};
	int m_WaitTicks {};
};

/**
 * @struct ActorBehavior
 * @brief The role of an actor: what it does by itself while no scripted move drives it.
 *
 * The role stays until another one replaces it (actor_create again, actor_action `behavior`).
 * A scripted walk only pauses it, and so does a participant reading the hammer dialogue.
 *
 *  - Idle    stands (and faces `m_LookAt` of the state);
 *  - Patrol  walks along `m_vPoints`, waiting on each, around (`m_Loop`) or back and forth;
 *  - Follow  keeps within `m_Distance` of `m_Target` (the group, the nearest participant or an
 *            actor) and is placed next to it once farther than `m_CatchUp` (a teleport, a wall).
 *
 * `m_Fight` comes on top of any role: the actor attacks the mobs of the scenario (`m_FightTag`
 * only, when set) within `m_Radius` and then goes back to its role — a guard returns home, a
 * patrol goes on, an escort catches up with the group.
 */
struct ActorBehavior
{
	enum class EMode
	{
		Idle,
		Patrol,
		Follow
	};

	EMode m_Mode {EMode::Idle};
	bool m_Run {};
	std::vector<ActorPatrolPoint> m_vPoints {};
	bool m_Loop {true};
	ActorRef m_Target {ActorRef::EKind::Group};
	float m_Distance {64.0f};
	//! A follower farther than this from its target is placed next to it; 0 = never.
	float m_CatchUp {1200.0f};
	bool m_Fight {};
	std::string m_FightTag {};
	float m_Radius {400.0f};

	//! "idle" | "patrol" | "follow"; nullopt for anything else.
	static std::optional<EMode> ParseMode(std::string_view Mode)
	{
		if(Mode == "idle")
			return EMode::Idle;
		if(Mode == "patrol")
			return EMode::Patrol;
		if(Mode == "follow")
			return EMode::Follow;
		return std::nullopt;
	}
};

/**
 * @struct ActorMove
 * @brief A scripted walk (actor_action move_to). It overrides the behaviour until it ends.
 */
struct ActorMove
{
	ActorRef m_Target {};
	//! Arrival distance for an actor or a player; a point uses ScenarioActorState::IsAt().
	float m_Distance {64.0f};
	//! Tick after which an actor that has not arrived is placed on the target; 0 = never.
	int64_t m_DeadlineTick {};
	//! Tells two moves apart: a component waits for its own move only.
	uint32_t m_Serial {};
	bool m_TeleportOnTimeout {true};
};

/**
 * @struct ScenarioActorState
 * @brief What a scenario tells its actor bot. The scenario writes it, the bot (CActorAI) reads it.
 *
 * Both sides hold the state through a shared_ptr: a bot that outlives its scenario by a tick
 * (it is destroyed on the next world tick) never reads freed memory.
 */
struct ScenarioActorState
{
	int m_BotID {};
	int m_WorldID {};
	//! Home of the actor: where it (re)spawns and where a fighter returns. Follows the last point
	//! it reached or was placed at.
	vec2 m_SpawnPos {};
	//! Participants of the scenario: only they see the actor, hear it and can talk to it.
	int64_t m_ClientMask {};
	//! Strength of a fighter, the same scale as the power of the scenario mobs.
	int m_Power {1};

	//! Scripted walk; while set it wins over the behaviour.
	std::optional<ActorMove> m_Move {};
	bool m_MoveRun {};
	uint32_t m_NextMoveSerial {1};
	//! What the actor faces while it stands (actor_action look_at).
	std::optional<ActorRef> m_LookAt {};

	ActorBehavior m_Behavior {};
	//! Patrol progress, owned by the bot.
	size_t m_PatrolIndex {};
	int m_PatrolStep {1};
	int64_t m_PatrolWaitUntil {};
	//! Mobs a fighter may attack, refreshed by the scenario every tick.
	std::vector<std::pair<int, int>> m_vEnemies {};

	bool IsEnemy(int ClientID, int MobID) const
	{
		return std::ranges::find(m_vEnemies, std::pair{ClientID, MobID}) != m_vEnemies.end();
	}
	//! The participant reading the hammer dialogue of the actor (-1: nobody); the role waits for
	//! them, so a patrol or an escort does not walk away from a conversation. Scenario-refreshed.
	int m_TalkingTo {-1};

	//! Dialogue opened by a hammer hit; null or empty makes the actor not conversational.
	std::shared_ptr<const ActorDialog> m_pDialog {};

	//! Starts a scripted walk and returns its serial.
	uint32_t StartMove(const ActorRef& Target, float Distance, bool Run, int64_t DeadlineTick, bool TeleportOnTimeout = true)
	{
		m_Move = ActorMove {Target, Distance, DeadlineTick, m_NextMoveSerial++, TeleportOnTimeout};
		m_MoveRun = Run;
		m_LookAt.reset();
		return m_Move->m_Serial;
	}
	//! Whether the scripted walk `Serial` still runs.
	bool IsMoving(uint32_t Serial) const { return m_Move && m_Move->m_Serial == Serial; }
	//! Whether the actor runs right now (a scripted walk or the role).
	bool IsRunning() const { return m_Move ? m_MoveRun : m_Behavior.m_Run; }
	//! Whether a follower at `Distance` from its target should be placed next to it at once.
	bool NeedsCatchUp(float Distance) const
	{
		return m_Behavior.m_Mode == ActorBehavior::EMode::Follow && m_Behavior.m_CatchUp > 0.0f && Distance > m_Behavior.m_CatchUp;
	}
	//! Replaces the behaviour and restarts its progress.
	void SetBehavior(ActorBehavior Behavior)
	{
		m_Behavior = std::move(Behavior);
		m_PatrolIndex = 0;
		m_PatrolStep = 1;
		m_PatrolWaitUntil = 0;
		m_vEnemies.clear();
	}

	//! Whether an actor at `Pos` has reached `Target`. The height is lenient: a point picked on
	//! the map is rarely exactly on the floor, and a tee cannot stand in the air anyway.
	static bool IsAt(vec2 Pos, vec2 Target)
	{
		return absolute(Pos.x - Target.x) <= 24.0f && absolute(Pos.y - Target.y) <= 64.0f;
	}
	//! Whether an actor at `Pos` is close enough to a moving target (another actor, a player).
	static bool IsNear(vec2 Pos, vec2 Target, float Distance)
	{
		return distance(Pos, Target) <= maximum(Distance, 24.0f);
	}

	/**
	 * @brief The patrol point after `Index`.
	 *
	 * Around (`Loop`): 0 1 2 0 1 2 …; back and forth: 0 1 2 1 0 1 …. `Step` is +1 or -1 and is
	 * turned around at the ends of a back-and-forth patrol.
	 */
	static size_t NextPatrolIndex(size_t Index, int& Step, size_t Count, bool Loop)
	{
		if(Count <= 1)
			return 0;
		if(Loop)
			return (Index + 1) % Count;
		if((Step > 0 && Index + 1 >= Count) || (Step < 0 && Index == 0))
			Step = -Step;
		return Step > 0 ? Index + 1 : Index - 1;
	}
};

/**
 * @file scenario_actors.h
 * @brief The actors of one scenario, addressed by the `tag` of the blueprint components.
 *
 * An actor is a scripted bot of the database (name, skin, equipment of `bot_id`) that only the
 * participants see. It cannot be damaged, hooked or pushed. By its role it stands, patrols or
 * follows the group (fighting the scenario mobs on the way, when asked) and does what actor_action
 * components tell it. Like the doors it belongs to
 * the scenario and not to a step — it stays until actor_remove or until the scenario stops.
 */
class ScenarioActors
{
public:
	ScenarioActors() = default;
	ScenarioActors(const ScenarioActors&) = delete;
	ScenarioActors& operator=(const ScenarioActors&) = delete;

	struct CreateParams
	{
		int m_BotID {};
		vec2 m_Position {};
		int m_Power {1};
		ActorBehavior m_Behavior {};
		std::shared_ptr<const ActorDialog> m_pDialog {};
	};

	/**
	 * @brief Creates the actor of the tag; an actor already stored under it is replaced.
	 * @return the bot, or nullptr for an unknown bot id, an empty tag or no free bot slot.
	 */
	CPlayerBot* Create(CGS* pGS, const std::string& Tag, CreateParams Params, int64_t ClientMask);
	//! Removes the actor of the tag (no death, no respawn). Returns false when there is none.
	bool Remove(std::string_view Tag);
	//! The bot of the tag while it exists.
	CPlayerBot* Find(std::string_view Tag) const;
	//! The state of the tag while its bot exists.
	ScenarioActorState* State(std::string_view Tag) const;
	//! Removes every actor; the scenario calls it when it stops.
	void Clear();

	//! Keeps the actors visible for the current participants only.
	void SetClientMask(int64_t ClientMask);
	//! Every living actor with its state (dead entries are dropped on the way).
	void ForEach(const std::function<void(const std::string& Tag, CPlayerBot& Bot, ScenarioActorState& State)>& Func);
	bool IsEmpty() const { return m_ActorsByTag.empty(); }

private:
	struct Actor
	{
		int m_ClientID {};
		std::shared_ptr<ScenarioActorState> m_pState;
	};

	CPlayerBot* FindBot(const Actor& Entry) const;

	CGS* m_pGS {};
	std::map<std::string, Actor, std::less<>> m_ActorsByTag;
};

#endif
