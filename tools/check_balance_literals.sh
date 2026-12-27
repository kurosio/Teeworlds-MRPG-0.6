#!/usr/bin/env bash
# Check the migrated knobs only. Legacy reads belong exclusively in TuningStore.
set -euo pipefail
cd "$(dirname "$0")/.."
store=src/game/server/core/balance/tuning_store.cpp
keys=$(grep -oE 'g_Config\.m_Sv[A-Za-z0-9_]+' "$store" | sort -u)
if git grep -nF -f <(printf '%s\n' "$keys") -- src/game/server ":(exclude)$store"; then
    exit 1
else
    status=$?
    [[ $status == 1 ]] || exit "$status"
fi
if grep -nE '0\.5f \* sqrtf\(Power\)|expGain / 3[,)]|calculate_loot_gain\(MobLevel, 10\)|MobLevel\) / 20\.0f' src/game/server/entities/ai_core/mob_ai.cpp; then
    exit 1
else
    status=$?
    [[ $status == 1 ]] || exit "$status"
fi
