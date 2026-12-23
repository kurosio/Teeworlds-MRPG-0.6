#!/usr/bin/env python3
import json
import subprocess
import sys

def main() -> int:
    if len(sys.argv) != 2:
        print("usage: balance_simulator_smoke.py <simulator-binary>", file=sys.stderr)
        return 2

    snapshot = {
        "schema": "mrpg.balance.snapshot.v1",
        "meta": {"snapshot_id": "balance-smoke", "server_commit": "smoke-test"},
        "config": {
            "quest_experience_percent_per_level": 40,
            "quest_gold_percent_per_level": 40,
            "repeatable_reward_max_level": 30,
            "guild_progression_percent_per_level": 5,
            "percent_products_by_price": 10,
            "boss_downscale_divider": 30,
            "scenario_min_power": 1,
            "scenario_max_power": 10000,
            "scenario_solo_stat_base_weight": 0.35,
            "scenario_group_stat_base_weight": 0.25,
            "scenario_diminishing_knee": 1500
        },
        "cohorts": [{
            "id": "test-level-4",
            "level": 4,
            "assumed": False,
            "bonuses": {
                "experience_pct": 10,
                "gold_pct": 20,
                "mob_drop_pct": 0,
                "mining_drop_pct": 10,
                "guild_quest_experience_level": 2
            },
            "profession_levels": {"miner": 1, "farmer": 1, "fisherman": 1},
            "attributes": {"Efficiency": 25, "Extraction": 10, "Patience": 10}
        }],
        "attribute_definitions": [],
        "items": [
            {"id": 1, "name": "Mob Drop", "data": {}},
            {"id": 2, "name": "Ore", "data": {}},
            {"id": 3, "name": "Quest Reward", "data": {}},
            {"id": 4, "name": "Crafted", "data": {}},
            {"id": 5, "name": "Trade Good", "data": {}},
            {"id": 10, "name": "Test Box", "data": {
                "random_box": [
                    {"item_id": 1, "value": 2, "chance": 75},
                    {"item_id": 2, "value": 1, "chance": 25}
                ]
            }}
        ],
        "mobs": [{
            "id": 7, "name": "Test Mob", "level": 20, "power": 100,
            "boss": False, "spawn_count": 3, "respawn_seconds": 10,
            "kill_seconds": 5, "kill_seconds_evidence": "observed",
            "drops": [{"item_id": 1, "amount": 2, "chance_pct": 50}]
        }],
        "nodes": [{
            "id": 4, "name": "Test Ore", "type": "ore", "level": 1,
            "health": 100, "respawn_seconds": 20, "action_seconds_per_hit": 0.5,
            "items": [{"item_id": 2, "weight": 1, "amount": 4}]
        }, {
            "id": 5, "name": "Test Fish", "type": "fish", "level": 1,
            "health": 20,
            "items": [{"item_id": 1, "weight": 1, "amount": 2}]
        }],
        "quests": [{
            "id": 9, "name": "Test Quest", "experience": 100, "gold": 100,
            "repeatable": False, "flags": "", "next_quest_id": 0,
            "rewards": [{"item_id": 3, "amount": 1}]
        }],
        "recipes": [{
            "id": 5, "item_id": 4, "item_amount": 1, "fee": 0,
            "required_items": [{"item_id": 2, "amount": 1}]
        }],
        "shops": [
            {
                "id": 8, "name": "Sell to player", "currency_item_id": 100,
                "sells_to_player": True, "buys_from_player": False,
                "storage_enabled": False,
                "trades": [{"item_id": 5, "amount": 1, "price": 8}]
            },
            {
                "id": 9, "name": "Buy from player", "currency_item_id": 100,
                "sells_to_player": False, "buys_from_player": True,
                "storage_enabled": False,
                "trades": [{"item_id": 5, "amount": 1, "price": 10}]
            }
        ],
        "scenario_power_cases": [{
            "id": "one-player",
            "base_power": 100,
            "group_scenario": False,
            "players": [{"attribute_budget": 1500}]
        }],
        "objective": {
            "owner_approved": True,
            "metrics": [{
                "path": "/mobs/0/cohorts/0/xp_per_hour",
                "target": 28080,
                "tolerance": 5000,
                "direction": "target",
                "weight": 1
            }]
        },
        "sensitivity_cases": [{
            "name": "kill-time-6s",
            "patches": [{"target": "mobs", "id": 7, "set": {"kill_seconds": 6}}]
        }],
        "variants": [{
            "name": "higher-mob-power",
            "patches": [{"target": "mobs", "id": 7, "set": {"power": 400}}]
        }]
    }

    result = subprocess.run(
        [sys.argv[1]],
        input=json.dumps(snapshot),
        text=True,
        capture_output=True,
        check=False,
        timeout=30
    )
    if result.returncode not in (0, 1):
        print(result.stderr, file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        return result.returncode or 2
    try:
        report = json.loads(result.stdout)
    except json.JSONDecodeError:
        print("simulator output was not valid JSON", file=sys.stderr)
        print(result.stderr, file=sys.stderr)
        print(result.stdout[:1000], file=sys.stderr)
        return 1

    assert report["verdict"] in ("ok", "warn"), report
    mob = report["mobs"][0]["cohorts"][0]
    assert mob["xp_base_per_kill"] == 36, mob
    assert mob["xp_after_bonus_per_kill"] == 39, mob
    assert mob["gold_base_per_kill"] == 10, mob
    assert mob["gold_after_bonus_per_kill"] == 12, mob
    assert mob["expected_drops"][0]["expected_amount_per_kill"] == 1.0, mob
    assert report["nodes"][0]["cohorts"][0]["actions_to_harvest"] == 4, report["nodes"][0]
    assert report["nodes"][0]["cohorts"][0]["expected_cycle_seconds"] == 22, report["nodes"][0]
    assert report["nodes"][0]["items"][0]["cohorts"][0]["expected_amount_per_harvest"] == 5.5, report["nodes"][0]
    fish = report["nodes"][1]
    assert fish["cohorts"][0]["expected_cycle_seconds"] == 14.5, fish
    assert fish["items"][0]["cohorts"][0]["expected_amount_per_harvest"] == 2.75, fish
    assert report["quests"][0]["cohorts"][0]["experience"] == 242, report["quests"][0]
    assert len(report["boxes"]) == 1, report
    assert len(report["trade_analysis"]["same_currency_spreads"]) == 1, report["trade_analysis"]
    assert report["trade_analysis"]["same_currency_spreads"][0]["gross_spread_per_item"] == 2, report["trade_analysis"]
    assert report["scenario_power"][0]["calculated_power"] == 124, report["scenario_power"]
    assert report["baseline_objective_score"]["available"] is True, report
    assert report["baseline_objective_score"]["weighted_score"] == 1.0, report
    assert report["variants"][0]["objective_score"]["available"] is True, report["variants"][0]
    robustness = report["variants"][0]["robustness"]
    assert robustness["available"] is True, robustness
    assert robustness["case_count"] == 1, robustness
    assert abs(robustness["worst_case_score"] - 0.064) < 0.000001, robustness
    print("balance simulator smoke: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
