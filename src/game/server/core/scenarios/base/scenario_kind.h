#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_KIND_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_KIND_H

/**
 * @file scenario_kind.h
 * @brief The kinds of scenario a blueprint runs in, and the mask that says who may use them.
 *
 * Universal scenarios have one participant. Dungeons and world events have a group.
 * Component masks can restrict extensions, but all built-in components support both forms.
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

/**
 * @brief Who a scenario or a component works for: one participant, or a group.
 *
 * The form is the coarse question an author asks first ("single-player scene or group scene?"),
 * the kind is the precise one. Both are checked, so a group component cannot be created in a
 * single-player scene and vice versa.
 */
enum ScenarioForm
{
	SCENARIOFORM_SINGLE = 1 << 0,
	SCENARIOFORM_GROUP = 1 << 1,

	SCENARIOFORM_ANY = SCENARIOFORM_SINGLE | SCENARIOFORM_GROUP,
};

//! Name of a form (or of a mask of forms) for the log.
inline const char* ScenarioFormName(int Form)
{
	switch(Form)
	{
		case SCENARIOFORM_SINGLE: return "single-player";
		case SCENARIOFORM_GROUP: return "group";
		case SCENARIOFORM_ANY: return "any";
		default: return "mixed";
	}
}

#endif
