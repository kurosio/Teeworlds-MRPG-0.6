#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_DEFAULT_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_DEFAULT_H

/**
 * @file default.h
 * @brief Umbrella header of the step components: include it and every JSON `type` works.
 *
 * Four headers, organised by *kind* of component — not one file per component:
 *
 *  - base.h        the bases a component derives from (no JSON types)
 *  - actions.h     acts and is done: message, emote, follow_camera, teleport, moving_disable,
 *                  restore_resources, quest_action, door_control, scenario_complete,
 *                  group_set_flags, group_set_lives, group_set_spawn, dungeon_complete
 *  - conditions.h  waits and decides: wait, dynamic_condition, condition_movement,
 *                  branch_random, use_chat_code, item_condition
 *  - objectives.h  owns a goal in the world: shootmarkers, pick_item_task, defeat_mobs,
 *                  activate_point
 *
 * The JSON name says where a component lives (see scenario_kind.h):
 *
 *  - no prefix — created in every kind and every form, so the same blueprint entry serves a
 *    tutorial, a dungeon and a world: `door_control`, `scenario_complete`, `item_condition`,
 *    `pick_item_task`, `shootmarkers`, `activate_point` and the actions;
 *  - `group_` — the type owns state of a group (`SceneForms`, `SCENARIOFORM_GROUP`) and is not
 *    created in a scenario of one participant: `group_set_flags`, `group_set_lives`,
 *    `group_set_spawn`;
 *  - `dungeon_` — the type belongs to the dungeon (`SceneKinds`): `dungeon_complete`;
 *  - `world_` — reserved for the world types; the world currently keeps none of its own, because
 *    `world_group_lives` and `world_complete` turned out to be group state and the plain
 *    completion.
 *
 * The registry refuses a type outside its mask and logs it, so a dungeon finish can never be the
 * accidental end of a tutorial and group state can never be set in a single-player scene.
 *
 * The names the older blueprints use are aliases of the current types (ComponentRegistry::Aliases()),
 * so an old file keeps its steps without a second implementation:
 *
 * | old name                  | current type                                   |
 * | ------------------------- | ---------------------------------------------- |
 * | `universal_door_control`  | `door_control`                                 |
 * | `dungeon_door_control`    | `door_control`                                 |
 * | `universal_condition_item`| `item_condition`                               |
 * | `universal_pick_item_task`| `pick_item_task`                               |
 * | `universal_shootmarkers`  | `shootmarkers`                                 |
 * | `world_complete`          | `scenario_complete`                            |
 * | `set_group_flags`         | `group_set_flags`                              |
 * | `set_group_lives`         | `group_set_lives`                              |
 * | `world_group_lives`       | `group_set_lives`                              |
 * | `set_group_spawn`         | `group_set_spawn`                              |
 * | `quest_condition`         | `dynamic_condition` (`quest_state` preset)     |
 * | `dungeon_activate_point`  | `activate_point`                               |
 *
 * Adding a component is three steps: write the class in the header of its kind, give it a
 * `static constexpr std::string_view Name` (the JSON `type` the editor writes), and add one
 * line to default.cpp. No list of components is kept anywhere else.
 */

#include "actions.h"
#include "base.h"
#include "conditions.h"
#include "objectives.h"

#endif
