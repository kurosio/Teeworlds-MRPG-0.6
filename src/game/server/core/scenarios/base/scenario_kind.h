#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_KIND_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_KIND_H

/**
 * @file scenario_kind.h
 * @brief The kinds of scenario a blueprint runs in, and the mask that says who may use them.
 *
 * The kind belongs to the run, not to a component: the scenario class answers it
 * (ScenarioBase::GetSceneKind), and a step component declares the kinds it is written for
 * (IStepComponent::SceneKinds). A universal component names every kind, a targeted one names its
 * own — `dungeon_complete` is a dungeon finish, `scenario_complete` is the completion of every
 * kind.
 *
 * The three kinds are the three blueprint modes of the editor (`scenario_mode`): `universal`
 * (a tutorial or a quest scene), `dungeon` and `world`.
 *
 * A second, coarser axis is who the run is edited for: ScenarioForm. `universal` is a scenario of
 * one participant, `dungeon` and `world` are scenarios of a group, so a component that sets group
 * state exists only in the group forms and a component that works for any participant exists in
 * both. The registry checks the form next to the kind, and the editor offers the palette of the
 * form that is being edited.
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
