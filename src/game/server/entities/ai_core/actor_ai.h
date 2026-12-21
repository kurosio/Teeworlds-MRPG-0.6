#ifndef GAME_SERVER_ENTITIES_AI_CORE_ACTOR_AI_H
#define GAME_SERVER_ENTITIES_AI_CORE_ACTOR_AI_H

#include "base_ai.h"

#include <cstdint>

struct ActorRef;
struct ScenarioActorState;

/**
 * @class CActorAI
 * @brief A scenario actor: it does what its ScenarioActorState says.
 *
 * A scripted walk (actor_action move_to) always comes first, then the fight (when its role
 * fights), then the role itself: stand, patrol or follow the group / a player / an actor. A
 * participant reading the hammer dialogue holds the role. The actor is a ghost for everybody (no
 * damage, no hook, no collision); a fighter deals damage, but still takes none.
 */
class CActorAI final : public CBaseAI
{
	ScenarioActorState* m_pState {};
	//! Serial of the walk the current path was computed for; a new walk drops the old path.
	uint32_t m_PathSerial {};
	//! Behaviour goal the current path was computed for.
	std::optional<vec2> m_BehaviorGoal {};

public:
	CActorAI(ScenarioActorState* pState, CPlayerBot* pPlayer, CCharacterBotAI* pCharacter);

	bool CanDamage(CPlayer* pFrom) override { return false; }
	bool IsConversational() override;

	void OnSpawn() override;
	void OnHandleTunning(CTuningParams* pTuning) override;
	void Process() override;
	void OnSnapDDNetCharacter(int SnappingClient, CNetObj_DDNetCharacter* pDDNetCharacter) override;

private:
	void ApplyGhostFlags();
	//! Position of a resolved reference right now.
	std::optional<vec2> TargetPos(const ActorRef& Ref) const;
	//! Runs the scripted walk; false when there is none (any more).
	bool ProcessMove();
	void ProcessPatrol();
	void ProcessFollow();
	//! Attacks the nearest enemy in range; false when there is none.
	bool ProcessFight();

	//! Walks towards `Goal`, dropping a path that was computed for another behaviour goal.
	void WalkTo(vec2 Goal);
	//! Stands still and faces the look-at target (or `Face`).
	void Stand(std::optional<vec2> Face = std::nullopt);
	//! Places the actor on `Pos` at once and makes it its home.
	void PlaceAt(vec2 Pos);
};

#endif
