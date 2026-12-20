#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_DEFAULT_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_DEFAULT_H

/**
 * @file default.h
 * @brief Umbrella header for the scenario-kind independent step components.
 *
 * The components used to live in this single file; they are now grouped by concern, one
 * header each, so a reader can find the behaviour of a JSON component without scrolling
 * through unrelated ones. Include this header to register/serve all of them at once
 * (scenario_dungeon.cpp, scenario_world.cpp, scenario_universal.cpp do exactly that).
 *
 * Layout:
 *  - player_aware.h     PlayerAwareComponent mixin (participants of any scenario kind)
 *  - condition_branch.h ConditionBranchComponent mixin (pass_step_id / timeout / fail_step_id)
 *  - presentation.h     message, follow_camera, wait, emote
 *  - player_actions.h   teleport, moving_disable, restore_resources
 *  - conditions.h       dynamic_condition, condition_movement
 *  - quests.h           quest_action, quest_condition
 *  - logic.h            branch_random, use_chat_code
 *  - combat.h           defeat_mobs
 *  - doors.h            universal_door_control (+ the legacy dungeon_door_control name)
 *  - group.h            set_group_flags, set_group_lives, set_group_spawn
 *  - objectives.h       universal_shootmarkers, universal_pick_item_task
 *  - universal.h        universal_condition_item
 *  - dungeon.h          dungeon_activate_point, dungeon_complete
 *  - world.h            world_group_lives, world_complete
 */

#include "combat.h"
#include "condition_branch.h"
#include "conditions.h"
#include "doors.h"
#include "group.h"
#include "logic.h"
#include "objectives.h"
#include "player_actions.h"
#include "player_aware.h"
#include "presentation.h"
#include "quests.h"

#endif
