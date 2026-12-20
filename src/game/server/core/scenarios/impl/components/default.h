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
 *                  restore_resources, quest_action, universal_door_control,
 *                  dungeon_door_control, set_group_flags, set_group_lives, set_group_spawn,
 *                  world_group_lives, dungeon_complete, world_complete
 *  - conditions.h  waits and decides: wait, dynamic_condition, condition_movement,
 *                  quest_condition, branch_random, use_chat_code, universal_condition_item
 *  - objectives.h  owns a goal in the world: universal_shootmarkers, universal_pick_item_task,
 *                  defeat_mobs, dungeon_activate_point
 *
 * Two rules keep a `type` where it belongs (see scenario_kind.h):
 *
 *  - a universal component is never bound to a scenario class, so the same blueprint entry
 *    serves a tutorial, a dungeon and a world (see base.h), and it is created in all of them;
 *  - a targeted component names its kind (`SceneKinds`) and exists only there: the dungeon keeps
 *    `dungeon_door_control`, `dungeon_activate_point` and its finish `dungeon_complete`, the
 *    world keeps `world_group_lives`. The registry refuses a targeted type in a foreign scenario
 *    and logs it, so a dungeon finish can never be the accidental end of a tutorial;
 *  - a group component names the form (`SceneForms`, `SCENARIOFORM_GROUP`): `set_group_flags`,
 *    `set_group_lives`, `set_group_spawn` and the targeted group types above are not created in a
 *    scenario of one participant. `world_complete` is not one of them: it is the completion of
 *    every kind — with sound and rewards — and the name is the legacy one.
 *
 * Names that came from the dungeon and world blueprints are presets of a universal component,
 * not separate implementations — the JSON name is kept, the code is not repeated:
 *
 * | legacy name            | universal component            | difference                     |
 * | ---------------------- | ------------------------------ | ------------------------------ |
 * | `dungeon_door_control` | `universal_door_control`       | none                           |
 * | `world_group_lives`    | `set_group_lives`              | none                           |
 * | `dungeon_complete`     | `world_complete`               | no sound, no rewards           |
 * | `quest_condition`      | `dynamic_condition`            | preset to `quest_state`        |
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
