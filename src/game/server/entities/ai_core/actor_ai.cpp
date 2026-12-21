#include "actor_ai.h"

#include <game/server/core/components/tunes/tune_zone_manager.h>
#include <game/server/core/scenarios/base/scenario_actors.h>
#include <game/server/entities/character_bot.h>
#include <game/server/gamecontext.h>
#include <algorithm>

namespace
{
	//! Near the end of a path Move() keeps its last direction; inside this range the actor
	//! steers straight at the point instead, so it stops on it rather than past it.
	constexpr float FINAL_APPROACH_DISTANCE = 96.0f;
	//! A behaviour goal keeps its path until it jumps this far (the next patrol point, a group
	//! that was teleported). A goal that merely walks on gets a fresh path every few ticks anyway
	//! (HandlePathFinder), so dropping the path for it would only make the actor stutter.
	constexpr float GOAL_REPATH_DISTANCE = 256.0f;
	//! A guard without enemies goes home once it is farther away than this.
	constexpr float HOME_DISTANCE = 64.0f;
	//! A follower starts walking again only past its distance plus this margin (no jitter).
	constexpr float FOLLOW_MARGIN = 32.0f;
}

CActorAI::CActorAI(ScenarioActorState* pState, CPlayerBot* pPlayer, CCharacterBotAI* pCharacter)
	: CBaseAI(pPlayer, pCharacter), m_pState(pState)
{
}

bool CActorAI::IsConversational()
{
	return m_pState->m_pDialog && !m_pState->m_pDialog->empty();
}

void CActorAI::ApplyGhostFlags()
{
	// a ghost for everybody: applied by the next HandleSafeFlags(), renewed every tick. A fighter
	// keeps its damage on, so its hits count; CanDamage() keeps it invulnerable all the same.
	constexpr int GHOST = SAFEFLAG_HAMMER_HIT_DISABLED | SAFEFLAG_COLLISION_DISABLED | SAFEFLAG_HOOK_HIT_DISABLED;
	const bool Fighter = m_pState->m_Behavior.m_Fight;
	m_pCharacter->SetSafeFlags(Fighter ? GHOST : GHOST | SAFEFLAG_DAMAGE_DISABLED);
}

void CActorAI::OnSpawn()
{
	ApplyGhostFlags();
	m_pPlayer->m_TargetPos = std::nullopt;
	m_pPlayer->m_PathHandle.Reset();
	m_PathSerial = 0;
	m_BehaviorGoal.reset();
	m_Target.Reset();
}

void CActorAI::OnHandleTunning(CTuningParams* pTuning)
{
	if(m_pState->IsRunning())
		return;

	pTuning->ApplyDiff(CTuneZoneManager::GetInstance().GetParams(ETuneZone::WALKING));
	m_pCharacter->m_TuneZoneOverride = (int)ETuneZone::WALKING;
}

std::optional<vec2> CActorAI::TargetPos(const ActorRef& Ref) const
{
	if(Ref.IsPoint())
		return Ref.m_Pos;
	const CCharacter* pChr = GS()->GetPlayerChar(Ref.m_ClientID);
	return pChr && pChr->IsAlive() ? std::optional<vec2>(pChr->GetPos()) : std::nullopt;
}

void CActorAI::Process()
{
	ApplyGhostFlags();

	// a scripted walk first, then the fight, then the role
	if(ProcessMove())
		return;
	const auto& Behavior = m_pState->m_Behavior;
	if(Behavior.m_Fight && ProcessFight())
		return;

	// a participant reads the hammer dialogue: the role waits and the actor faces them
	if(m_pState->m_TalkingTo >= 0)
	{
		const CCharacter* pReader = GS()->GetPlayerChar(m_pState->m_TalkingTo);
		Stand(pReader ? std::optional<vec2>(pReader->GetPos()) : std::nullopt);
		return;
	}

	switch(Behavior.m_Mode)
	{
		case ActorBehavior::EMode::Idle:
			// a guard walks back to its post after a fight; a plain idle actor stays where it is
			if(Behavior.m_Fight && distance(m_pCharacter->GetPos(), m_pState->m_SpawnPos) > HOME_DISTANCE)
				WalkTo(m_pState->m_SpawnPos);
			else
				Stand();
			break;
		case ActorBehavior::EMode::Patrol:
			ProcessPatrol();
			break;
		case ActorBehavior::EMode::Follow:
			ProcessFollow();
			break;
	}
}

bool CActorAI::ProcessMove()
{
	auto& Move = m_pState->m_Move;
	if(!Move)
	{
		m_PathSerial = 0;
		return false;
	}

	// a new walk must not follow the path that was computed for the previous goal
	if(m_PathSerial != Move->m_Serial)
	{
		m_pPlayer->m_PathHandle.Reset();
		m_PathSerial = Move->m_Serial;
		m_BehaviorGoal.reset();
		m_Target.Reset();
	}

	const auto Goal = TargetPos(Move->m_Target);
	if(!Goal)
	{
		// the actor or the player to walk to is gone: the walk is over
		Move.reset();
		return false;
	}

	const vec2 Pos = m_pCharacter->GetPos();
	const bool Arrived = Move->m_Target.IsPoint() ? ScenarioActorState::IsAt(Pos, *Goal) :
		ScenarioActorState::IsNear(Pos, *Goal, Move->m_Distance);
	if(Arrived)
	{
		if(Move->m_Target.IsPoint())
			m_pState->m_SpawnPos = *Goal;
		else
			m_pState->m_SpawnPos = Pos;
		Move.reset();
		Stand(Goal);
		return true;
	}

	// stuck for too long: the scene goes on, the actor is placed where it should be
	if(Move->m_DeadlineTick && Server()->Tick() >= Move->m_DeadlineTick)
	{
		PlaceAt(Move->m_Target.IsPoint() ? *Goal : *Goal - vec2(Pos.x < Goal->x ? Move->m_Distance : -Move->m_Distance, 0.0f));
		Move.reset();
		return true;
	}

	m_pPlayer->m_TargetPos = *Goal;
	m_pCharacter->Move();
	const float DistanceX = Goal->x - Pos.x;
	if(absolute(DistanceX) < FINAL_APPROACH_DISTANCE && absolute(DistanceX) > 4.0f)
		m_pCharacter->m_Input.m_Direction = DistanceX > 0.0f ? 1 : -1;
	return true;
}

void CActorAI::ProcessPatrol()
{
	auto& State = *m_pState;
	const auto& vPoints = State.m_Behavior.m_vPoints;
	if(vPoints.empty())
	{
		Stand();
		return;
	}

	State.m_PatrolIndex = minimum(State.m_PatrolIndex, vPoints.size() - 1);
	const auto& Point = vPoints[State.m_PatrolIndex];

	if(State.m_PatrolWaitUntil)
	{
		if(Server()->Tick() < State.m_PatrolWaitUntil)
		{
			Stand();
			return;
		}
		State.m_PatrolWaitUntil = 0;
		State.m_PatrolIndex = ScenarioActorState::NextPatrolIndex(State.m_PatrolIndex, State.m_PatrolStep, vPoints.size(), State.m_Behavior.m_Loop);
		return;
	}

	if(ScenarioActorState::IsAt(m_pCharacter->GetPos(), Point.m_Pos))
	{
		State.m_SpawnPos = Point.m_Pos;
		State.m_PatrolWaitUntil = Server()->Tick() + maximum(1, Point.m_WaitTicks);
		Stand();
		return;
	}

	WalkTo(Point.m_Pos);
}

void CActorAI::ProcessFollow()
{
	const auto& Behavior = m_pState->m_Behavior;
	const auto Goal = TargetPos(Behavior.m_Target);
	if(!Goal)
	{
		Stand();
		return;
	}

	const float Distance = distance(m_pCharacter->GetPos(), *Goal);
	// far behind (the group was teleported, the path is blocked): placed next to the target
	if(m_pState->NeedsCatchUp(Distance))
	{
		const vec2 Pos = m_pCharacter->GetPos();
		PlaceAt(*Goal - vec2(Pos.x < Goal->x ? Behavior.m_Distance : -Behavior.m_Distance, 0.0f));
		return;
	}

	// walking until within the distance, standing until farther than distance + margin
	const bool Walking = m_BehaviorGoal.has_value();
	if(Distance > Behavior.m_Distance + (Walking ? 0.0f : FOLLOW_MARGIN))
	{
		WalkTo(*Goal);
		return;
	}

	m_pState->m_SpawnPos = m_pCharacter->GetPos();
	Stand(Goal);
}

bool CActorAI::ProcessFight()
{
	const vec2 Pos = m_pCharacter->GetPos();
	const float Radius = m_pState->m_Behavior.m_Radius;

	// keep the current enemy while it is one; else the nearest enemy in range
	const CCharacter* pEnemy = nullptr;
	if(!m_Target.IsEmpty() && std::ranges::find(m_pState->m_vEnemies, m_Target.GetCID()) != m_pState->m_vEnemies.end())
	{
		pEnemy = GS()->GetPlayerChar(m_Target.GetCID());
		if(pEnemy && distance(Pos, pEnemy->GetPos()) > Radius * 1.5f)
			pEnemy = nullptr;
	}
	if(!pEnemy)
	{
		float Best = Radius;
		for(int ClientID : m_pState->m_vEnemies)
		{
			const CCharacter* pChr = GS()->GetPlayerChar(ClientID);
			if(!pChr || !pChr->IsAlive())
				continue;
			const float Distance = distance(Pos, pChr->GetPos());
			if(Distance <= Best)
			{
				Best = Distance;
				pEnemy = pChr;
			}
		}
	}

	if(!pEnemy)
	{
		m_Target.Reset();
		return false;
	}

	if(m_Target.GetCID() != pEnemy->GetPlayer()->GetCID())
	{
		// a new enemy: drop the path of the role (a patrol point, the group) and chase it
		m_Target.Set(pEnemy->GetPlayer()->GetCID(), 100);
		m_pPlayer->m_PathHandle.Reset();
	}
	m_BehaviorGoal.reset();
	m_pPlayer->m_TargetPos = pEnemy->GetPos();
	m_pCharacter->SelectWeaponAtRandomInterval();
	m_pCharacter->Fire();
	m_pCharacter->Move();
	return true;
}

void CActorAI::WalkTo(vec2 Goal)
{
	if(!m_BehaviorGoal || distance(*m_BehaviorGoal, Goal) > GOAL_REPATH_DISTANCE)
	{
		m_pPlayer->m_PathHandle.Reset();
		m_BehaviorGoal = Goal;
	}

	const vec2 Pos = m_pCharacter->GetPos();
	m_pPlayer->m_TargetPos = Goal;
	m_pCharacter->Move();
	const float DistanceX = Goal.x - Pos.x;
	if(absolute(DistanceX) < FINAL_APPROACH_DISTANCE && absolute(DistanceX) > 4.0f)
		m_pCharacter->m_Input.m_Direction = DistanceX > 0.0f ? 1 : -1;
}

void CActorAI::Stand(std::optional<vec2> Face)
{
	m_BehaviorGoal.reset();
	m_pPlayer->m_TargetPos = std::nullopt;
	m_pCharacter->m_Input.m_Direction = 0;
	m_pCharacter->m_Input.m_Jump = 0;
	m_pCharacter->m_Input.m_Hook = 0;

	if(m_pState->m_LookAt)
		Face = TargetPos(*m_pState->m_LookAt);
	if(Face)
		m_pCharacter->SetAim(*Face - m_pCharacter->GetPos());
}

void CActorAI::PlaceAt(vec2 Pos)
{
	m_pState->m_SpawnPos = Pos;
	m_pPlayer->m_PathHandle.Reset();
	m_BehaviorGoal.reset();
	m_pCharacter->PlaceAt(Pos, m_pPlayer->GetMaskVisibleForClients());
}

void CActorAI::OnSnapDDNetCharacter(int SnappingClient, CNetObj_DDNetCharacter* pDDNetCharacter)
{
	// let the client predict the ghost: players walk through the actor and cannot hook it
	pDDNetCharacter->m_Flags |= CHARACTERFLAG_COLLISION_DISABLED | CHARACTERFLAG_HOOK_HIT_DISABLED;
}
