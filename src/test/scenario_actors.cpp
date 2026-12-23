#include <gtest/gtest.h>

#include <base/big_int.h>
#include <game/server/core/scenarios/base/scenario_actors.h>

// An actor has arrived when it stands on the point; a point picked on the map is rarely exactly
// on the floor, so the height is more lenient than the width.
TEST(ScenarioActors, ArrivalIsTightSidewaysAndLenientInHeight)
{
	const vec2 Target(1000.0f, 500.0f);
	EXPECT_TRUE(ScenarioActorState::IsAt(Target, Target));
	EXPECT_TRUE(ScenarioActorState::IsAt(vec2(1024.0f, 500.0f), Target));
	EXPECT_TRUE(ScenarioActorState::IsAt(vec2(976.0f, 564.0f), Target));
	EXPECT_TRUE(ScenarioActorState::IsAt(vec2(1000.0f, 436.0f), Target));

	EXPECT_FALSE(ScenarioActorState::IsAt(vec2(1025.0f, 500.0f), Target));
	EXPECT_FALSE(ScenarioActorState::IsAt(vec2(975.0f, 500.0f), Target));
	EXPECT_FALSE(ScenarioActorState::IsAt(vec2(1000.0f, 565.0f), Target));
	EXPECT_FALSE(ScenarioActorState::IsAt(vec2(1000.0f, 435.0f), Target));
}

// Meeting another actor or a player: within the distance, never closer than a tee allows.
TEST(ScenarioActors, MeetingUsesTheDistance)
{
	const vec2 Target(0.0f, 0.0f);
	EXPECT_TRUE(ScenarioActorState::IsNear(vec2(64.0f, 0.0f), Target, 64.0f));
	EXPECT_FALSE(ScenarioActorState::IsNear(vec2(65.0f, 0.0f), Target, 64.0f));
	EXPECT_TRUE(ScenarioActorState::IsNear(vec2(20.0f, 0.0f), Target, 0.0f));
}

TEST(ScenarioActors, StateStartsStandingAndSilent)
{
	const ScenarioActorState State;
	EXPECT_FALSE(State.m_Move.has_value());
	EXPECT_FALSE(State.m_LookAt.has_value());
	EXPECT_FALSE(State.IsRunning());
	EXPECT_EQ(State.m_ClientMask, 0);
	EXPECT_EQ(State.m_Behavior.m_Mode, ActorBehavior::EMode::Idle);
	EXPECT_FALSE(State.m_pDialog);
}

// A component waits for its own walk only: a newer walk (another component) ends the wait.
TEST(ScenarioActors, EveryWalkHasItsOwnSerial)
{
	ScenarioActorState State;
	State.m_LookAt = ActorRef {};
	const uint32_t First = State.StartMove(ActorRef {ActorRef::EKind::Point, vec2(10.0f, 0.0f)}, 64.0f, true, 0);
	EXPECT_TRUE(State.IsMoving(First));
	EXPECT_TRUE(State.IsRunning());
	EXPECT_FALSE(State.m_LookAt.has_value());

	const uint32_t Second = State.StartMove(ActorRef {ActorRef::EKind::Actor, {}, "smith"}, 64.0f, false, 0, false);
	EXPECT_NE(First, Second);
	EXPECT_FALSE(State.IsMoving(First));
	EXPECT_TRUE(State.IsMoving(Second));
	EXPECT_FALSE(State.m_Move->m_TeleportOnTimeout);
	EXPECT_FALSE(State.IsRunning());

	State.m_Move.reset();
	EXPECT_FALSE(State.IsMoving(Second));
}

TEST(ScenarioActors, PatrolGoesAroundOrBackAndForth)
{
	int Step = 1;
	size_t Index = 0;
	std::vector<size_t> vAround;
	for(int i = 0; i < 6; ++i)
		vAround.push_back(Index = ScenarioActorState::NextPatrolIndex(Index, Step, 3, true));
	EXPECT_EQ(vAround, (std::vector<size_t> {1, 2, 0, 1, 2, 0}));

	Step = 1;
	Index = 0;
	std::vector<size_t> vBack;
	for(int i = 0; i < 6; ++i)
		vBack.push_back(Index = ScenarioActorState::NextPatrolIndex(Index, Step, 3, false));
	EXPECT_EQ(vBack, (std::vector<size_t> {1, 2, 1, 0, 1, 2}));

	Step = 1;
	EXPECT_EQ(ScenarioActorState::NextPatrolIndex(0, Step, 1, false), 0u);
}

TEST(ScenarioActors, NewBehaviourStartsFromItsFirstPoint)
{
	ScenarioActorState State;
	State.m_PatrolIndex = 2;
	State.m_PatrolStep = -1;
	State.m_PatrolWaitUntil = 99;
	State.m_vEnemies = {{3, 17}, {4, 18}};
	EXPECT_TRUE(State.IsEnemy(3, 17));
	EXPECT_FALSE(State.IsEnemy(3, 18));

	ActorBehavior Escort;
	Escort.m_Mode = ActorBehavior::EMode::Follow;
	Escort.m_Fight = true;
	Escort.m_Run = true;
	State.SetBehavior(Escort);
	EXPECT_EQ(State.m_PatrolIndex, 0u);
	EXPECT_EQ(State.m_PatrolStep, 1);
	EXPECT_EQ(State.m_PatrolWaitUntil, 0);
	EXPECT_TRUE(State.m_vEnemies.empty());
	EXPECT_TRUE(State.IsRunning());
}

TEST(ScenarioActors, BlueprintNamesOfTargetsAndBehaviours)
{
	EXPECT_EQ(ActorRef::ParseKind("actor"), ActorRef::EKind::Actor);
	EXPECT_EQ(ActorRef::ParseKind("player"), ActorRef::EKind::Player);
	EXPECT_EQ(ActorRef::ParseKind("group"), ActorRef::EKind::Group);
	EXPECT_EQ(ActorRef::ParseKind("point"), ActorRef::EKind::Point);
	EXPECT_EQ(ActorRef::ParseKind(""), ActorRef::EKind::Point);

	EXPECT_EQ(ActorBehavior::ParseMode("idle"), ActorBehavior::EMode::Idle);
	EXPECT_EQ(ActorBehavior::ParseMode("patrol"), ActorBehavior::EMode::Patrol);
	EXPECT_EQ(ActorBehavior::ParseMode("follow"), ActorBehavior::EMode::Follow);
	// fighting is a switch on top of a role, not a role of its own
	EXPECT_FALSE(ActorBehavior::ParseMode("fight").has_value());
	EXPECT_FALSE(ActorBehavior::ParseMode("dance").has_value());
}

TEST(ScenarioActors, FollowerFollowsTheGroupAndCatchesUp)
{
	ScenarioActorState State;
	// a new follower follows the group and catches up past 1200 units
	EXPECT_EQ(State.m_Behavior.m_Target.m_Kind, ActorRef::EKind::Group);
	EXPECT_FLOAT_EQ(State.m_Behavior.m_Distance, 64.0f);
	EXPECT_FALSE(State.NeedsCatchUp(5000.0f)); // only a follower catches up

	ActorBehavior Follow;
	Follow.m_Mode = ActorBehavior::EMode::Follow;
	State.SetBehavior(Follow);
	EXPECT_FALSE(State.NeedsCatchUp(1200.0f));
	EXPECT_TRUE(State.NeedsCatchUp(1201.0f));

	Follow.m_CatchUp = 0.0f; // never
	State.SetBehavior(Follow);
	EXPECT_FALSE(State.NeedsCatchUp(100000.0f));
}

TEST(ScenarioActors, RoleStaysUntilReplacedAndAWalkOnlyPausesIt)
{
	ScenarioActorState State;
	ActorBehavior Follow;
	Follow.m_Mode = ActorBehavior::EMode::Follow;
	State.SetBehavior(Follow);

	// a scripted walk runs on top of the role and leaves it as it was
	const uint32_t Serial = State.StartMove(ActorRef {}, 64.0f, true, 0);
	EXPECT_TRUE(State.IsMoving(Serial));
	EXPECT_TRUE(State.IsRunning());
	State.m_Move.reset();
	EXPECT_EQ(State.m_Behavior.m_Mode, ActorBehavior::EMode::Follow);
	EXPECT_FALSE(State.IsRunning());

	// only a new role replaces it
	State.SetBehavior(ActorBehavior {});
	EXPECT_EQ(State.m_Behavior.m_Mode, ActorBehavior::EMode::Idle);
	EXPECT_FALSE(State.m_Behavior.m_Fight);
}
