# Quest rewards

## Formula

Experience and gold scale with the level of the active combat profession:

```text
reward = base amount × (100 + (level − 1) × percent) / 100
```

## Settings

The settings in `autoexec_server.cfg` are independent:

```cfg
sv_quest_experience_percent_per_level 40
sv_quest_gold_percent_per_level 40
sv_quest_repeatable_reward_max_level 30
```

- Percent settings: range `0..1000`; `0` disables the corresponding scaling.
- At 40% a base amount of 100 gives 100 at level 1, 460 at level 10 and 4060 at level 100.
- The fractional part is discarded; the result is clamped to `0..INT_MAX` before bonuses.
- For repeatable quests the growth of the reward is limited by the level
  `sv_quest_repeatable_reward_max_level`: at 30 and 40% the maximum multiplier is 12.6, above
  that the amount does not grow.

## Implementation

All the logic is in `CQuestDescription`:

- `CReward::Init()` stores the base amounts from the database (`Exp` and `Money`);
  `GetExperience()` and `GetGold()` read them.
- `CalculateReward()` returns a scaled copy without changing the base amounts.
- `ApplyReward()` calculates both rewards before granting experience and credits them through
  the account with the existing bonuses.

## Scope

- The menu uses the same `CalculateReward()` and shows the amounts before bonuses.
- A level-up caused by the quest itself does not increase its reward.
- The player's gold balance does not affect the calculation.
- The rewards for completing every quest type are scaled.
- Item rewards of individual steps and activity coins are not changed.
- The parameters should be tuned using the server's economy and progression statistics.
