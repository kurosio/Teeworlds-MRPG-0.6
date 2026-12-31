#include <game/server/core/tools/path_finder_vertex.h>
#include <engine/server/world_state.h>
#include <gtest/gtest.h>

namespace
{
	using EAction = CWorldState::EAction;
}

TEST(WorldState, SharedRequestAndLastDeparture)
{
	CWorldState State;
	EXPECT_EQ(State.Request(), EWorldStatus::Preparing);
	EXPECT_EQ(State.Request(), EWorldStatus::Preparing);
	EXPECT_EQ(State.EndTick(false, false), EAction::Prepare);
	State.Complete(true);
	EXPECT_EQ(State.Request(), EWorldStatus::Ready);
	EXPECT_EQ(State.EndTick(false, false), EAction::None);
	EXPECT_EQ(State.EndTick(false, true), EAction::None);
	EXPECT_TRUE(State.Active());
	EXPECT_EQ(State.EndTick(false, false), EAction::Release);
	EXPECT_FALSE(State.Active());
	EXPECT_EQ(State.EndTick(false, false), EAction::None);
	EXPECT_EQ(State.Request(), EWorldStatus::Preparing);
}

TEST(WorldState, FailedBatchCanRetry)
{
	CWorldState State;
	State.Complete(false);
	EXPECT_EQ(State.Request(), EWorldStatus::Failed);
	EXPECT_EQ(State.Request(), EWorldStatus::Failed);
	EXPECT_EQ(State.EndTick(false, false), EAction::None);
	EXPECT_EQ(State.Request(), EWorldStatus::Preparing);
	EXPECT_EQ(State.EndTick(false, false), EAction::Prepare);
	State.Complete(true);
	EXPECT_EQ(State.Request(), EWorldStatus::Ready);
}

TEST(WorldState, AbandonedRequestExpires)
{
	CWorldState State;
	State.Request();
	EXPECT_EQ(State.EndTick(false, false), EAction::Prepare);
	EXPECT_EQ(State.EndTick(false, false), EAction::None);
	EXPECT_FALSE(State.Active());
}

TEST(WorldState, OneRemainingWaiterKeepsPreparationAlive)
{
	CWorldState State;
	State.Request();
	State.Request();
	EXPECT_EQ(State.EndTick(false, true), EAction::Prepare);
	EXPECT_EQ(State.Request(), EWorldStatus::Preparing);
	EXPECT_EQ(State.EndTick(false, false), EAction::Prepare);
	State.Complete(true);
	EXPECT_EQ(State.Request(), EWorldStatus::Ready);
}

TEST(WorldState, PermanentWorldStaysActive)
{
	CWorldState State;
	State.Complete(true);
	EXPECT_EQ(State.EndTick(true, false), EAction::None);
	EXPECT_TRUE(State.Active());
}

TEST(WorldRoutes, CyclesInvalidEdgesAndReload)
{
	PathFinderVertex Graph;
	Graph.init(5);
	Graph.addEdge(0, -1);
	Graph.addEdge(1, 5);
	Graph.addEdge(0, 1);
	Graph.addEdge(1, 2);
	Graph.addEdge(2, 0);
	Graph.addEdge(2, 3);
	EXPECT_EQ(Graph.findPath(0, 3), (std::vector<int>{0, 2, 3}));
	EXPECT_EQ(Graph.findPath(3, 0), (std::vector<int>{3, 2, 0}));
	EXPECT_TRUE(Graph.findPath(0, 4).empty());
	EXPECT_TRUE(Graph.findPath(-1, 0).empty());
	Graph.init(2);
	EXPECT_TRUE(Graph.findPath(0, 1).empty());
	EXPECT_EQ(Graph.findPath(1, 1), (std::vector<int>{1}));
	Graph.clear();
	EXPECT_TRUE(Graph.findPath(0, 0).empty());
}
