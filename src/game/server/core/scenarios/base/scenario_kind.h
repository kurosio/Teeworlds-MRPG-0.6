#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_KIND_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_KIND_H

/**
 * @file scenario_kind.h
 * @brief The kinds of scenario a blueprint runs in, and the mask that says who may use them.
 *
 * The kind belongs to the run, not to a component: the scenario class answers it
 * (ScenarioBase::GetSceneKind), and a step component declares the kinds it is written for
 * (IStepComponent::SceneKinds). A universal component names every kind, a targeted one names its
 * own — `dungeon_complete` is a dungeon finish, `world_complete` is a world finish.
 *
 * The three kinds are the three blueprint modes of the editor (`scenario_mode`): `universal`
 * (a tutorial or a quest scene), `dungeon` and `world`.
 */
enum SceneKind
{
	SCENEKIND_UNIVERSAL = 1 << 0,
	SCENEKIND_DUNGEON = 1 << 1,
	SCENEKIND_WORLD = 1 << 2,

	SCENEKIND_ALL = SCENEKIND_UNIVERSAL | SCENEKIND_DUNGEON | SCENEKIND_WORLD,
};

//! Name of one kind (or of a mask of kinds) for the log.
inline const char* SceneKindName(int Kind)
{
	switch(Kind)
	{
		case SCENEKIND_UNIVERSAL: return "universal";
		case SCENEKIND_DUNGEON: return "dungeon";
		case SCENEKIND_WORLD: return "world";
		case SCENEKIND_ALL: return "any";
		default: return "mixed";
	}
}

#endif
